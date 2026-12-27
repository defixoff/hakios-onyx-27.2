# Миграция `onyx` (Redmi Turbo 4 Pro / POCO F7, SM8735) на Darwin 27.2 (`xnu-12377.121.6`)

Рабочая директория: `d:\onyxios\darwin-27.2\` (база: `oosexgang/hakios-xnu-kernel`, ветка `common` @ `e72c3ed`).
Сборка XNU ведётся на быстрой WSL ext4 (`/root/xnu-12377-darwin27`), готовое ядро копируется в `build/mach.development.bcm2837`.

**Работа на 20 декабря 2026 года.** [Стабилизация RAMFS, SpringBoard и диагностика](PORT-ONYX-P0.md) · [Сборка отдельного образа с Metal и M2V](ONYX-METAL27.md). Состояние поздних сессий описано в разделе 4. Для сравнения запусков оставляем штатные образы без изменений.

**Первый запуск 7 декабря 2026 года.** На реальном `onyx` достигнут экран блокировки iOS 27.2 (`24B119`) с аппаратным GPU Adreno 825 (`metal2vulkan over Turnip`), 7 ядрами CPU и активным тачскрином NT38771 (RAM-only, без прошивки флеша).

## 1. Состояние подсистем и артефактов

| Подсистема | Файлы | Статус |
|---|---|---|
| **Пакет платы и SoC (`onyx` / `sm8735`)** | `arch/arm64/boot/dts/onyx/board.dts`, `soc.dtsi`, `README.md` | Готово, проходит `tools/boards.py check` (`3 boards, 3 SoCs: ok`). Заданы `tlmm = <0x0f100000>`, RPMh (`0x17a20000` / `cmd-db 0x81c60000`), SPMI v7 (`0x0c400000`), EPSS (`0x17d91000`, 4 домена), Adreno 825 (`0x03d00000`), DPU v10 `VIG0`/`CTL0` (`0x0ae05000`/`0x0ae16000`) + `cont_splash` (`0xfc800000`, `flip-region 0x02b00000`), а также **`gic-redist-size = <0x00200000>`** и **`gic-redist-stride = <0x00040000>`**. |
| **Кнопки (PMIC arbiter v7)** | `drivers/board/buttons.c`, `drivers/board/spmi.h`, `board.dts` (`buttons-pmic`) | Скомпилировано, но на железе останавливается на проверке версии арбитра (`knows versions 5, 7 and 8 only`) — требует доработки. |
| **Тачскрин (Novatek NT38771 THP)** | `drivers/board/nt38771.c`, `drivers/board/board.h` (`HAKIOS_HAS_TOUCH_NT38771`), `drivers.c`, `Kconfig`, `include/board/input.h`, `kernel/patches/0001-build.patch` | **Подтверждено на телефоне:** CSOT SRAM FW загружается, `onyx-touch: live THP 18x39 tracking active (seq=0x4, hdr-fast=1)`. |
| **GPU (Adreno 825, `gen8_6_0`, `0x44030000`) + `BoardGPU`** | `drivers/board/adreno_a8xx.c`, `adreno_a8xx.h`, `adreno.c`, `drivers/iokit/BoardGPU.cpp`, `board.h` (`HAKIOS_HAS_GPU_A8XX`) | **Подтверждено на телефоне:** GMU + HFI + SMMU + SQE/AQE/ZAP + IRQ 332 (`THE GPU STAYS ON`). В `BoardGPU.cpp` исправлен `kMsmSetParam` (отказ на `MSM_PARAM_EN_VM_BIND`) и добавлена совместимость селектора `0x7d` для 24-байтного `userBuffer` от Turnip. GPU работает за `~200 мкс` на сабмит, `0` ошибок `OutOfMemory`. |
| **Ядро Darwin 27.2 (`xnu-12377.121.6`)** | `build/mach.development.bcm2837` (`18.68 МБ`) | Собрано и слинковано (`cctools` + `iPhoneOS16.5.sdk`), `62 of 62` Kconfig-символов активны. Загружается на всех 7 ядрах (`bootcpu=1 cpus=7`) без паник. |
| **UEFI загрузчик + U-Boot образ** | `build/loader.efi` (`94 КБ`), `build/onyx-darwin27-boot.img` (`1.51 МБ`) | Собран с `onyx` в `platforms.h` (с GICv3 stride `0x40000`), реальным `DeviceTree.bin` из IPSW `24B119` (`DeviceTree.n104ap.im4p`) и упакован с U-Boot `onyx` (`mkubootimg.py`, `--usb`). |
| **Прошивки устройства** | `firmware/onyx/fw/` | `novatek_nt38771_o10u_fw_csot.bin`, `_tm.bin`, `gen80600_gmu.bin`, `gen80000_sqe.fw`, `gen80000_aqe.fw`, `gen80000_zap.mbn`. |
| **Userland + Metal + `root26-darwin.apfs`** | `build/root26-darwin.apfs` (`15.44 МБ`) | 25 `arm64e` (PAC00) библиотек `inj26.sh` (`BUILD=24B119`), `stage0`, 612 `jobs26`, все 6 прошивок `onyx`, **`HakiosMetal.bundle`** (`23 МБ`, `metal2vulkan` + `AdrenoMetal`) и **`libvulkan_freedreno.dylib`** (`11 МБ`, Turnip `a8xx`). |
| **Системный образ `system27-prune.apfs`** | `build/system27-prune.apfs` (`3.98 GiB`, `4 272 099 328` байт; копия из `/root/darwin27-24B119/`) | Распакован `iPhone12,1_27.2_24B119_Restore.ipsw`, снят PAC (`pacstrip`), патчен FIPS (`fips26.py`), урезан через `PRUNED_APPS_RAM` под лимит `fastboot stage` (`< 4 GiB − 1`). |
| **Скрипт запуска на Windows** | `boot-onyx-d27.ps1`, `boot-onyx-d27.bat` | Полный RAM-only запуск (холодный и быстрый тёплый старт за `0.8 с` при резидентном `system27-prune.apfs`), таймер `loader_return_after`, автоснятие лога в `logs/`. |

## 2. Итоги первого реального запуска (2026-12-07)

### Исправленные в ходе bring-up проблемы
1. **Ранний крэш в `_gic_v3_irq_cpu_init` (`esr=0x96000010` на `+0x20008`):** добавлены `gic-redist-size = <0x00200000>` и `gic-redist-stride = <0x00040000>` в `soc.dtsi`, пересобран `loader.efi` и `onyx-darwin27-boot.img`.
2. **Паника `launchd_cache_loader[26]: Unable to find AMFI`:** добавлен обязательный бутарг `launchd_unsecure_cache=1`.
3. **SIGSEGV `backboardd` в Turnip (`_util_vma_heap_alloc` ← `tu_CreateDevice`):** в `BoardGPU.cpp` `kMsmSetParam` возвращал `Success` на `MSM_PARAM_EN_VM_BIND` (`0x16`), из-за чего Turnip включал `has_vm_bind = true` при неинициализированной VMA-куче. Исправлено (принимаются только `0x0b`/`0x0c`/`0x0d`, остальным `kIOReturnUnsupported`).
4. **Зависание на яблоке (`ERROR_OUT_OF_DEVICE_MEMORY` в `metal2vulkan` на no-copy буферах):** `libvulkan_freedreno.dylib` слал `HAKIOS_GPU_USER_MEMORY` (`24` байта) на селектор `0x7d`, где в `darwin-27.2` находился `kHakiosGPUWorked` (`40` байт). В `BoardGPU.cpp` добавлена совместимость по размеру структуры.

### Подтверждено на железе (`logs/darwin27-2026-12-07_15-41-38.log` + 5-минутный прогон)
- **7 ядер CPU** (`bootcpu=1 cpus=7`), **CPUfreq** `ok` (`2016+ МГц`), **DDR** `ok` (`16383` на `MC0`/`SH0`).
- **Тачскрин NT38771:** `live THP 18x39 tracking active`.
- **GPU Adreno 825 + Metal:** `HakiosMetal[backboardd 36]: device: Adreno (TM) 825 (metal2vulkan over Turnip)`, `0` крэшей `backboardd` и `SpringBoard`, аппаратные сабмиты `~200 мкс`.
- **Дисплей / UI:** `SpringBoard` завершил холодный старт (`swap 5 layer 0: surface 3 (828x1792 'BGRA')`) и **дошёл до экрана блокировки iOS 27.2** (~175–185 с на холодном старте без кэша шейдеров), после чего телефон перезагрузился в стоковый fastboot.

## 3. Как собирать и запускать

### Пересборка ядра после правок
```bash
cd /mnt/d/onyxios/darwin-27.2
XNU_SRC=/root/xnu-12377-darwin27 \
XNUDEPS=/root/xnu-12377-hakios-deps \
THEOS=/root/theos \
kernel/build.sh
cp /root/xnu-12377-darwin27/BUILD/obj/mach.development.bcm2837 build/
```

### Пересборка `loader.efi` и `onyx-darwin27-boot.img` (после правок `board.dts` / `soc.dtsi` / `arch/arm64/boot/`)
```bash
cd /mnt/d/onyxios/darwin-27.2
python3 tools/boards.py check
IDENTITY=/root/darwin27-24B119/DeviceTree.bin arch/arm64/boot/build.sh
cp arch/arm64/boot/loader.efi build/loader.efi
cd /root/metroid-kern
python3 /mnt/d/onyxios/darwin-27.2/arch/arm64/boot/mkpayload.py --usb -o /tmp/onyx-d27-usb.bin loader.efi=/mnt/d/onyxios/darwin-27.2/build/loader.efi
python3 tools/mkubootimg.py -d onyx -u /root/metroid-kern/u-boot/build-onyx/u-boot.bin -l /mnt/d/onyxios/darwin-27.2/build/loader.efi -p /tmp/onyx-d27-usb.bin -o /mnt/d/onyxios/darwin-27.2/build/onyx-darwin27-boot.img
rm -f /tmp/onyx-d27-usb.bin
```

### Запуск на телефоне (Windows PowerShell / `.bat`)
```powershell
# Стандартный 3-минутный запуск с GPU (или двойной клик по boot-onyx-d27.bat):
powershell -NoProfile -ExecutionPolicy Bypass -File d:\onyxios\darwin-27.2\boot-onyx-d27.ps1 -SessionSec 180

# 5-минутный запуск с GPU:
powershell -NoProfile -ExecutionPolicy Bypass -File d:\onyxios\darwin-27.2\boot-onyx-d27.ps1 -SessionSec 300
```

## 4. Актуализация 20 декабря 2026

Локально собраны и проверены [диагностическое ядро P0](build/onyx-p0.SaRugN/mach.development.bcm2837) и [отдельный root с Metal](build/onyx-metal27.5LDAtS/root26-darwin.apfs). Штатный комплект сохранён. Порядок сравнения на устройстве — исходная пара, новое ядро со старым root, затем то же ядро с новым root. Аппаратные результаты этих кандидатов пока отсутствуют.

Продолжение работы и разбор поздних логов в [PORT-ONYX-P0.md](PORT-ONYX-P0.md). Данные разделов 1–3 относятся к первому запуску. В сессии 19-37-12 уже видны опрос кнопок, три flip-буфера, регулирование частот по температуре, DCS и запуск радио. Установление Wi-Fi-соединения требует проверки. В 15-41-38 и 19-37-12 сработал таймер возврата. В последней сессии отдельно зафиксированы отказы RAMFS, SQLite full, отказ доступа к кэшу M2V и SIGABRT SpringBoard при запросе пути контейнера обоев.

### Исторические задачи первого запуска

1. **Причина ребута после экрана блокировки:**
   - В конце 180-секундного прогона наблюдалась нехватка свободной памяти (`memory: free 32 MB`, `ramfs: page allocation failed (4 total)`) и отсутствие термоконтроля (`thermal: this board's file has no thermal { }`) на 7 ядрах.
   - Снять лог с `-SessionSec 210` (до момента ребута) и проверить стабильность с `cpus=4` / добавленным `thermal { }`.
2. **Ускорение холодного старта (~175 с → <45 с):**
   - Добавить предпрогретый `m2v` кэш шейдеров в `root26-darwin.apfs`.
3. **Аппаратный `fb_flip` (DPU v10 `VIG0`/`CTL0`):**
   - В логе сейчас `MiniIOMobileFramebuffer: flipping: the display block's registers have no clock: off` — разобраться, почему `dispcc` / `VIG0` отключает flip на Darwin 27.2.
4. **Кнопки (`buttons.c`):**
   - Разобраться с ошибкой `buttons: this driver knows versions 5, 7 and 8 of the arbiter only: no buttons` на `onyx`.
5. **Термоконтроль (`thermal`):**
   - Добавить узел `thermal { }` в `arch/arm64/boot/dts/onyx/board.dts`.
