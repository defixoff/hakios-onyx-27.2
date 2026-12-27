# HakiOS — Darwin 27.2 (iOS 27.2) на Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`)

[English](README.md) · **Русский**

> **У нас всё вышло — всё работает! Полное дерево исходников, пакет устройства `onyx`, файлы U-Boot (board/DTS/DTB) и инструкции по сборке опубликованы.**
> Этот репозиторий содержит рабочий порт **Darwin 27.2 (`xnu-12377.121.6`, сборка `24B119`)** на **Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`, Qualcomm Snapdragon 8s Gen 4 / SM8735)** на базе **HakiOS**.

---

## Обзор

**HakiOS для `onyx`** запускает ядро Apple XNU (`12377.121.6`) и окружение Darwin 27.2 / iOS 27.2 непосредственно на железе Redmi Turbo 4 Pro / POCO F7 — **как полностью из оперативной памяти (RAM-only), так и в режиме Dual Boot с UFS-накопителя**.

- **Все ключевые подсистемы работают на реальном железе:** **~28 с** до интерфейса, **100.3 FPS в среднем / до 120–122 FPS в пике** с аппаратным **UBWC 5.0** и **~73% on-chip GMEM**, **0 паник ядра**, **0 `SIGBUS`**, **0 крашей UI / ADSP / `AegirPoster`**, а также рабочие **сотовый модем (LTE/UMTS, SIM, IMEI)**, **входящие и исходящие голосовые звонки без эха** (аппаратное эхо- и шумоподавление **Qualcomm Fluence SMECNS v2** с динамической загрузкой в `audiopd` через FastRPC + TrustZone-кучу, far-end `EC_REF` и чистое переключение **разговорный динамик ↔ громкая связь**), **SMS и USSD (`*100#`)**, **полоски сотовой сети и Wi-Fi в статус-баре**, **App Store и Apple ID** (`UniXNU/AppleAuthStore` + `sapd` Mescal + `unixnu-anisetted`), **задняя и фронтальная камеры (30 FPS в `Camera.app`)**, **двойной микрофон (`WCD9378` + Диктофон)**, **оба стереодинамика (`AW88261`) и 85 штатных рингтонов iOS**, **датчики ADSP SSC (автоповорот, Компас с градусами, тумблер автояркости)**, **Wi-Fi 7**, **Bluetooth**, **вибрация (`AW86927`)**, **зарядка (Xiaomi MCA GLINK + `SC8581` 14V OVP + USB-C PD/QC 9V + JEITA)**, **нативное «Состояние аккумулятора»**, **яркость**, **фонарик**, **Dynamic Island и статус-бар `Split828`**, **Dual Boot на UFS** и **установщик `.ipa`-приложений**.
- **RAM-only и UFS Dual Boot (без лимитов размера):** поддерживаются и безопасный запуск через `fastboot boot` (без записи во флеш; **128 MiB XNUP payload** и **>4 GiB `system.apfs`** через `oem ramdisk append`), и автономный one-shot dual boot с `boot_b` на UFS с постоянным 58 GiB APFS `/private/var` и автоматическим возвратом в Android после перезагрузки.
- **Полный комплект для сборки `onyx-boot.img` включён в репозиторий:** `arch/arm64/boot/dts/onyx/`, `devices/onyx/u-boot/files/{board,configs,drivers,dts}`, `devices/onyx/u-boot/install.env`, `devices/onyx/prebuilt/{device-tree.dtb,mkbootimg.py}` и `tools/mkubootimg.py` — ничего не потеряно в `.gitignore`.

### Цепочка загрузки

```text
ABL (fastboot boot onyx-boot.img)
  └─► HakiOS U-Boot (onyx)
        └─► xnuloader (EFI)
              └─► XNU 12377.121.6 (Darwin 27.2)
                    └─► launchd ─► backboardd ─► SpringBoard (iOS 27.2 / 24B119)
```

---

## Целевое железо

| Компонент | Аппаратная платформа `onyx` |
| --- | --- |
| **Устройство** | Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`) |
| **SoC** | Qualcomm Snapdragon 8s Gen 4 (`SM8735` / `TUNA-1-AB`) — 7× Cortex-A720 + 1× Cortex-X4 |
| **GPU** | Qualcomm Adreno 825 (`gen8_6_0`) |
| **Дисплей** | 1280×2772 @ 120 Гц OLED (DSC video-mode, `o10u`), DPU v10 `INTF_1` + QSEED4 v3.4 |
| **Тачскрин** | Novatek `NT38771` THP (SPI) |
| **Связь** | Qualcomm `WCN7750` (Wi-Fi 7 `ath12k` + Bluetooth Orion UART), сотовый модем SM8735 MPSS + QMI LOC |
| **Аудио** | Qualcomm ADSP (AudioReach SPF/GPR + FastRPC `audiopd` Fluence SMECNS v2) + двойной усилитель `AW88261` + двойной микрофон `WCD9378` |
| **Вибромотор** | Awinic `AW86927` (`@0x5a`) LRA с родной прошивкой волновых форм |
| **Камеры** | Задняя 50 МП `Sony IMX882` (C-PHY 3-trio) + фронтальная 20 МП `OV20B40` (D-PHY 4-lane) + 8 МП `OV08F` через SM8735 `CSIPHY`/`CSID-lite`/`IFE-lite` |
| **Питание и PMIC** | PMIC Arbiter v7 (`PMK8550` / `PMXR2230`), топливный датчик `TI BQ27Z561` (`@0x55`), `SC8581` OVP/charge pump (`@0x6f`), Xiaomi MCA ADSP GLINK |

---

## Текущий статус (проверено на железе — 27 декабря 2026)

| Подсистема | Статус | Подтверждённые детали |
| --- | --- | --- |
| **Ядро XNU и SMP** | ✅ Работает | 7 активных ядер CPU (Edge Scheduler), динамический EPSS `cpu_gov` + адаптивная парковка Prime X4 и при выключенном экране (`0x77` / `0x3`), адаптивный RPMh DDR (`ddr=3`: `16383`/`1024`/`512`), `kmem` VA 12 ГБ, RAMFS submap 256 МБ, 0 паник / 0 `SIGBUS` |
| **Загрузчик и лимиты** | ✅ Работает | `onyx-boot.img` (HakiOS U-Boot + `xnuloader`), **128 MiB XNUP payload** (127 MiB доступно), **>4 GiB `system.apfs`** через `oem ramdisk append` |
| **Дисплей и Scanout** | ✅ Работает | DPU v10 `INTF_1` + APPS SMMU Direct Scanout (`flip_buffers=3`, 0 underruns, 0 flush timeouts), `fb_hz=120` |
| **GPU (Adreno 825)** | ✅ Работает | Metal → Vulkan (`metal2vulkan` v2 + `mtlb_llvm35_upgrade`) → Turnip (`arm64e PAC00`, **on-chip GMEM ~73%**, аппаратный **UBWC 5.0**), динамический GPU governor (`gpu8_gov=1`: `264–1150 МГц`), IRQ GIC SPI `332`, `GPU_SUBMIT_CMDS=512`, **чистые Control Center и Liquid Glass**, 0 крашей `AegirPoster` |
| **Тачскрин и кнопки** | ✅ Работает | Novatek `NT38771` THP (жесты, плавный скролл), PMIC v7 Power и Vol± |
| **Яркость и автояркость** | ✅ Работает | DSI v2.9 Command DMA (`backlight_dma=1`) + `AppleARMBacklight` ползунок в Control Center + **тумблер автояркости** в Настройках (`hw.backlight.auto`) |
| **Термоконтроль и питание** | ✅ Работает | TSENS 39/39, двухуровневый thermal (`guard 75/67 °C` + `EPSS 78/70 °C`), адаптивная парковка Prime X4 и сна экрана, адаптивный DDR (`ddr=3`), динамический GPU governor, сон драйверов: **70–77 °C** под нагрузкой Wi-Fi + LTE + BT + UI, **−56% расхода батареи** |
| **Wi-Fi 7** | ✅ Работает | `WCN7750` (`ath12k`), сканирование, WPA2 4-way handshake (`47 мс`), `BLOCK ACK 64`, DHCP IPv4/IPv6, интернет в Safari, чистый стоп (`121 мс`) |
| **Bluetooth** | ✅ Работает | `WCN7750` Orion UART (`bt=2`), загрузка прошивки, `bluetoothd` подключён, живое BLE-сканирование (`340+` LE-отчётов / 30 с, 0 ошибок) |
| **Сотовый модем, звонки, SMS и USSD** | ✅ Работает | SM8735 MPSS (`mpss_sm8735.h`), SIM `READY`, регистрация в LTE/UMTS, IMEI, **полоски сети и Wi-Fi в статус-баре**, **USSD (`*100#`)**, **отправка и приём SMS**, **чистые входящие и исходящие голосовые звонки без эха** — аппаратное **Qualcomm Fluence SMECNS v2** (`smecns_v2_module_fvxiii.so.1`) динамически загружается в `audiopd` через FastRPC (`INIT_CREATE_STATIC` + TrustZone-куча 8 МБ по адресу `0xec000000`) с far-end `EC_REF`, VCPM-калибровкой и переключением **разговорный динамик ↔ громкая связь**. *(Мобильные данные `cell_data=1` / IPA v5.5 временно отключены до фикса SM8735 IPA Assert)* |
| **GPS / Геопозиция** | ✅ Работает | Служба QMI LOC активна на модеме (`ENGINE LOCK DONE`) + `libhakios-gnss.dylib` / `libhakios-locationd.dylib` |
| **App Store и Apple ID** | ✅ Работает | `UniXNU/AppleAuthStore` (`libunixnu_apple_auth_store.dylib`), `sapd` Mescal (`127.0.0.1:8099`), `unixnu-anisetted` (`127.0.0.1:6969`) с UTC-синхронизацией по `Date:` от GSA и фиксом `RemoteUIController` |
| **ADSP, стереодинамики, рингтоны и микрофоны** | ✅ Работает | 11-шаговый ADSP + SPF/GPR + FastRPC `audiopd`, `LPAIF_VA` (`SD1`, 48 кГц I2S), **верхний и нижний стереодинамики `AW88261`**, `libhakios-audiotune.dylib` + `libhakios-volume.dylib`, **85 локальных рингтонов iOS 27.2** (`/Library/Ringtones`) и **двойной микрофон `WCD9378`** (`adsp_mic_ios=2`, SoundWire v2 + Диктофон) |
| **Вибрация и фонарик** | ✅ Работает | `AW86927` (`@0x5a`) с родной прошивкой волн (`haptic=5`); фонарик `PMXR2230` (`torch=3`) с термозащитой |
| **Батарея, зарядка и Battery Health UI** | ✅ Работает | Топливный датчик `TI BQ27Z561` (`@0x55`), нативное **«Состояние аккумулятора»** (`libhakios-batteryhealth.dylib`), зарядка Xiaomi MCA GLINK (`3A` ICL/FCC, `ibus=2.83 A`, чистый ток `+0.8–1.14 A`), `SC8581` 14V OVP + JEITA + USB-C PD/QC 9V |
| **Камеры** | ✅ Работает | Задняя **50 МП Sony IMX882** (C-PHY) и фронтальная **20 МП OV20B40** (D-PHY) в `Camera.app` на **30.0 FPS** (`cam8=7`), пропорции 1:1, CCM/LSC/AWB/AE, селфи-зеркалирование, переключение камер и фотосъёмка, 0 ошибок CRC |
| **Датчики (ADSP SSC)** | ✅ Работает | ADSP FastRPC + SSC (`sensors.pack`, `mag_cal`) + `CoreMotion`: **автоповорот**, **Компас** (шкала + градусы) и **автояркость** |
| **Установщик `.ipa` и UI** | ✅ Работает | `installerd` + `libhakios-installer.dylib` + `ldid` + авто-Metal/Vulkan для установленных приложений; Dynamic Island (`island=2868`), статус-бар `Split828`, иконки Настроек, клавиатура Spotlight |
| **UFS-хранилище и Dual Boot** | ✅ Работает | Чтение и запись UFS через UEFI (`ufs=2 ufs_write=1 var_apfs=1`) + автономный one-shot dual boot с `boot_b`, постоянный 58 GiB APFS `/private/var` и автовозврат в Android |

---

## Быстрая сборка и запуск (RAM-only)

> **Требования:** Linux / WSL2 (`Ubuntu`, x86_64) с `clang`, `lld`, `aarch64-linux-gnu-gcc`, `python3`, `fastboot`, Theos iOS 16.5 SDK/toolchain, а также легально полученный IPSW iOS 27.2 (`24B119`) и прошивки вашего устройства.

### 1. Сборка `onyx-boot.img` (HakiOS U-Boot для `onyx`)

Все файлы платы, DTS, UFS, defconfig и prebuilt DTB для `onyx` уже включены в `devices/onyx/`:
- `devices/onyx/u-boot/files/configs/hakios_onyx_defconfig`
- `devices/onyx/u-boot/files/board/qualcomm/hakios-onyx.env`
- `devices/onyx/u-boot/files/dts/upstream/src/arm64/qcom/sm8735-onyx.dts`
- `devices/onyx/u-boot/files/drivers/ufs/{ufs-qcom.c,ufs-uclass.c,ufs.h}`
- `devices/onyx/u-boot/install.env`
- `devices/onyx/prebuilt/{device-tree.dtb,mkbootimg.py}`

Клонируйте `hakios-uefi` (зафиксированный коммит `1c65228`), скопируйте файлы `onyx`, соберите U-Boot и упакуйте `onyx-boot.img`:

```bash
git clone https://github.com/oosexgang/hakios-uefi.git uefi
git -C uefi checkout 1c65228
cp -a devices/onyx/u-boot/files/* uefi/u-boot/files/
uefi/u-boot/apply.sh onyx
uefi/u-boot/build.sh onyx
python3 tools/mkubootimg.py -d onyx -o onyx-boot.img
```

### 2. Сборка `hakios-kernel` (XNU 12377.121.6 для `onyx`)

```bash
BOARD=onyx bash kernel/build.sh
```

### 3. Сборка `system.apfs` (с 85 локальными рингтонами + `rb-sa-ci` + `sapd`) и `root.apfs`

```bash
# Сначала распакуйте IPSW iOS 27.2 (24B119) через darwin/tools/unpack.sh
BOARD=onyx ONYX_RAM_PROFILE=rb-sa-ci IOS=/path/to/darwin27-24B119 \
  LAUNCHDAEMONS=/path/to/darwin27-24B119/jobs26 \
  SAPD_DIR=/path/to/sapd-build \
  python3 darwin/tools/mkimage26.py --prune system.apfs
```

### 4. Запуск в режиме RAM-only

```bash
fastboot boot onyx-boot.img
# После запуска xnuloader отправьте system.apfs и payload.bin (hakios-kernel + root.apfs + cmdline)
./boot-onyx-d27.ps1 -Kernel ./hakios-kernel -Root ./root.apfs -SessionSec 180
```

---

## Правовая информация

- Проект создан исключительно в **образовательных и исследовательских целях**.
- **Никакие проприетарные файлы Apple** (IPSW, системные образы, прошивки, приватные бинарники) не размещаются в этом репозитории.
- Все прошивки и образы ОС пользователь готовит локально из файлов, которыми владеет на законных основаниях.

---

## Благодарности

Огромное и искреннее спасибо авторам и участникам **[ios-hyper](https://github.com/melvincarroz/ios-hyper)** и **[ios-onyx](https://github.com/arbuxiktech/ios-onyx)** за их колоссальный вклад в развитие iOS/Darwin на устройствах Qualcomm Snapdragon! Без фундаментальной архитектуры `melvincarroz/ios-hyper` и глубоких наработок под платформу SM8735 (`onyx`) из `arbuxiktech/ios-onyx` этот порт Darwin 27.2 / iOS 27.2 для Redmi Turbo 4 Pro продвигался бы гораздо медленнее. Огромное уважение за открытый код и вклад в сообщество!

- **[ios-hyper (`melvincarroz/ios-hyper`)](https://github.com/melvincarroz/ios-hyper)** — базовая архитектура Darwin 27 на Snapdragon, компоненты userland (`mg_extra`, установщик `.ipa`, `m2v`, ADSP/SPF, инструменты VCPM-калибровки голоса, IPA/MPSS/QMI, ориентиры по SM8850 / Adreno Gen8)
- **[ios-onyx (`arbuxiktech/ios-onyx`)](https://github.com/arbuxiktech/ios-onyx)** — адаптации для SM8735 / POCO F7 (`onyx`): интеграция `UniXNU/AppleAuthStore`, микрофон WCD9378 (`sm8735_mic.inc` + SPF), модем SM8735 MPSS / IPA 5.5 и UFS 4.0, правки Turnip для Adreno 825, таблицы сенсора OV08F
- **[HakiOS (`hakios-xnu-kernel`)](https://github.com/oosexgang/hakios-xnu-kernel)** — база ядра XNU 12377.121.6, загрузчик, APFS и архитектура драйверов
- **Mesa / Freedreno Turnip** — открытый драйвер Vulkan для Adreno 8xx
- **Apple Inc.** — открытое ядро XNU (APSL 2.0)
