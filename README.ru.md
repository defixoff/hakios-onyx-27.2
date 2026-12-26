# HakiOS — Darwin 27.2 (iOS 27.2) на Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`)

[English](README.md) · **Русский**

> **Анонс:** Полное дерево исходников, пакет устройства и инструкции по сборке будут опубликованы в ближайшее время.
> Этот репозиторий посвящён порту **Darwin 27.2 (`xnu-12377.121.6`, сборка `24B119`)** на **Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`, Qualcomm Snapdragon 8s Gen 4 / SM8735)** на базе **HakiOS**.

---

## Обзор

**HakiOS для `onyx`** запускает ядро Apple XNU (`12377.121.6`) и окружение Darwin 27.2 / iOS 27.2 непосредственно на железе Redmi Turbo 4 Pro / POCO F7 — **как полностью из оперативной памяти (RAM-only), так и в режиме Dual Boot с UFS-накопителя**.

- **RAM-only и UFS Dual Boot:** поддерживаются и безопасный запуск через `fastboot boot` (без записи во флеш), и автономный one-shot dual boot с `boot_b` на UFS с постоянным 58 GiB APFS `/private/var` и автоматическим возвратом в Android после перезагрузки.
- **Аппаратное ускорение 120 Гц:** полноценный стек Metal поверх Vulkan (`metal2vulkan` v2 + Mesa Turnip `arm64e PAC00` с on-chip GMEM и аппаратным UBWC 5.0) на **Adreno 825** в связке с **APPS SMMU Direct Scanout** на DPU v10, с полностью исправленным **Control Center** и **Liquid Glass**.
- **Рабочая база для ежедневного тестирования:** **~28 с** до интерфейса, пик **до 120–122 FPS** (**`100.32 FPS`** взвешенно в движении с аппаратным UBWC 5.0 и **~73% on-chip GMEM**), **0 паник ядра**, **0 `SIGBUS`**, **0 крашей UI**, а также рабочие **задняя и фронтальная камеры (30 FPS в `Camera.app`)**, **датчики ADSP SSC (автоповорот, Компас с градусами, тумблер автояркости)**, **Wi-Fi 7**, **Bluetooth**, **верхний и нижний стереодинамики и звук в приложениях (`AW88261`)**, **вибрация (`AW86927`)**, **зарядка (Xiaomi MCA GLINK + `SC8581` 14V OVP + USB-C PD / QC 9V + JEITA)**, **батарея и нативное «Состояние аккумулятора»**, **яркость**, **фонарик**, **Dynamic Island и статус-бар `Split828`**, **хранилище UFS и dual boot** и **установщик `.ipa`-приложений**.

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
| **Беспроводная связь** | Qualcomm `WCN7750` (Wi-Fi 7 `ath12k` + Bluetooth Orion UART) |
| **Аудио** | Qualcomm ADSP (AudioReach SPF/GPR) + двойной усилитель `AW88261` + кодек `WCD9378` |
| **Вибромотор** | Awinic `AW86927` (`@0x5a`) LRA с родной прошивкой волновых форм |
| **Камеры** | Задняя 50 МП `Sony IMX882` (C-PHY 3-trio) + фронтальная 20 МП `OV20B40` (D-PHY 4-lane) + 8 МП `OV08F` через SM8735 `CSIPHY`/`CSID-lite`/`IFE-lite` |
| **Питание и PMIC** | PMIC Arbiter v7 (`PMK8550` / `PMXR2230`), топливный датчик `TI BQ27Z561` (`@0x55`), `SC8581` OVP/charge pump (`@0x6f`), Xiaomi MCA ADSP GLINK |

---

## Текущий статус (подтверждено на железе — 26.12.2026)

| Подсистема | Статус | Подтверждённые детали |
| --- | --- | --- |
| **Ядро XNU и SMP** | ✅ Работает | Активны 7 ядер CPU (Edge Scheduler), динамический EPSS `cpu_gov` + адаптивная парковка Prime X4 / сна (`0x77` / `0x3`), адаптивный RPMh DDR (`ddr=3`: `16383`/`1024`/`512`), `kmem` VA 12 ГБ, RAMFS submap 256 МБ, 0 паник / 0 `SIGBUS` |
| **Дисплей и Scanout** | ✅ Работает | DPU v10 `INTF_1` + APPS SMMU Direct Scanout (`flip_buffers=3`, 0 underruns, 0 flush timeouts), `fb_hz=120` |
| **GPU (Adreno 825)** | ✅ Работает | Metal → Vulkan (`metal2vulkan` v2 + `mtlb_llvm35_upgrade`) → Turnip (`arm64e PAC00`, **on-chip GMEM ~73% / `sysmem_auto 0.58%`**, аппаратный **UBWC 5.0**), **динамический GPU governor (`gpu8_gov=1`: `264 MHz` простой / `644–1150 MHz` работа, 4 уровня GMU BW, `frame_us=3000`)**, GIC SPI `332` IRQ, `GPU_SUBMIT_CMDS=512`, 0 зависаний GPU и 0 перезапусков `backboardd`, **чистый Control Center и Liquid Glass** |
| **Тачскрин и кнопки** | ✅ Работает | Novatek `NT38771` THP (жесты, прокрутка), аппаратные кнопки Power и Vol± через PMIC v7 |
| **Подсветка и автояркость** | ✅ Работает | DSI v2.9 Command DMA (`backlight_dma=1`) + `AppleARMBacklight` (рабочий ползунок яркости в Control Center) + **тумблер автояркости** в Настройках (`MGGetBoolAnswer` interpose + `PSBrightnessSettingsDetail` + сохранение `hw.backlight.auto` в ядре) |
| **Термоконтроль и питание** | ✅ Работает | TSENS 39/39, двухуровневый thermal (`guard 85/77 °C` + `EPSS 88/80 °C`, откат по 2 шага, `low_power_steps=3`), адаптивная парковка Prime X4 и сна, адаптивный DDR (`ddr=3`), динамический GPU governor (`gpu8_gov=1`), сон драйверов (`nt38771`/`buttons`/`ssc`): **−56% среднего тока (`-1048 → -456 mA`)**, средняя температура **−9.5 °C** (`85.9 → 76.4 °C`) |
| **Wi-Fi 7** | ✅ Работает | `WCN7750` (`ath12k`), сканирование, WPA2 4-way handshake (`47 мс`), `BLOCK ACK 64`, DHCP IPv4/IPv6, интернет в Safari (`35.88 МБ` RX, 0 паник, чистая остановка `121 мс`) |
| **Bluetooth** | ✅ Работает | `WCN7750` Orion UART (`bt=2`), загрузка прошивок, `bluetoothd` подключён, живое BLE-сканирование (`340+` LE-отчётов / 30 с, определяются устройства Apple, 0 ошибок) |
| **ADSP, стереодинамики и звук в приложениях** | ✅ Работает | Полный 11-шаговый запуск ADSP и SPF/GPR линк (чистая остановка `31 мс`), `LPAIF_VA` (`SD1`, 48 кГц I2S), **оба стереодинамика — верхний и нижний `AW88261`** (`0x34`/`0x35`, `SYSST=0x0311`, фикс `spksw gpio183` EGPIO `BIT(12)`), `libhakios-audiotune.dylib` (6/6 цепочек) + `libhakios-volume.dylib`, системные звуки, рингтоны и звук в приложениях |
| **Вибрация** | ✅ Работает | `AW86927` (`@0x5a`, chip ID `0x9270`, `haptic=5 haptic_tap_gain=0x58`), родная прошивка `aw8697_haptic.bin` (11 волн) + безопасный fallback, приятный тактильный отклик в UI и рингтонах |
| **Батарея и Состояние аккумулятора** | ✅ Работает | `TI BQ27Z561` по TLMM bitbang I2C (`@0x55`) — живые SOC, напряжение, ток, температура и циклы в ядре и SpringBoard UI + **нативное «Состояние аккумулятора»** в Настройках (`libhakios-batteryhealth.dylib`: макс. ёмкость %, циклы, статус зарядки) |
| **Фонарик / Вспышка** | ✅ Работает | `PMXR2230` LED-вспышка (`torch=3`) с многоуровневой регулировкой яркости и термозащитой |
| **Установщик `.ipa`** | ✅ Работает | `installerd` + `libhakios-installer.dylib` (хуки `+` и меню редактирования в SpringBoard) + `ldid` + автоматический Metal/Vulkan для установленных `.ipa` (`metal_apps`) |
| **Полировка UI iOS** | ✅ Работает | Dynamic Island (`island=2868`, `13/13` хуков + `mg_extra`), **статус-бар `Split828`** (единый % внутри иконки батареи), иконки Настроек (`libhakios-iconagent.dylib`), клавиатура Spotlight (`libhakios-spotlight.dylib`), **Control Center и Liquid Glass без артефактов** |
| **Хранилище UFS и Dual Boot** | ✅ Работает | Чтение и запись UFS через UEFI (`ufs=2 ufs_write=1 var_apfs=1`) + автономный one-shot dual boot с `boot_b` (`root_apfs=ufs_darwin`), постоянный 58 GiB APFS `/private/var` на разделе `darwin`, фикс `pmap_assert_free` в `ufs_var_strategy`, 0 паник, 118–122 FPS, автовозврат в Android (RAM-only режим также сохранён) |
| **Камеры** | ✅ Работает | Обе камеры — задняя (**Sony IMX882**, 4096×3072 RAW10 C-PHY) и фронтальная (**OV20B40**, 2592×1944 RAW10 D-PHY) — работают в iOS 27.2 `Camera.app` на стабильных **30.0 FPS** (`cam8=7` `/dev/hakios-camera` + `libhakios-capture.dylib` + `libhakios-camapp.dylib`), пропорции превью 1:1, калибровка CCM/LSC/AWB/AE, чистые блики, селфи-зеркалирование, переключение камер и фотосъёмка, 0 паник / 0 CRC-ошибок *(опционально позже: VCM автофокус и ширик `OV08F`)* |
| **Датчики (ADSP SSC)** | ✅ Работает | ADSP FastRPC (`SM8735` SMMU `0x1004`/`0x1044`, `/persist/`, `sensors.pack` 430 записей) + SSC (калибровка `mag_cal`, акселерометр/гироскоп/магнитометр/ALS) + `CoreMotion` (`motion.m`): работают **автоповорот**, **Компас** (шкала и градусы) и **автояркость** (`tsl2522_fb` ALS `MSG_ON_CHANGE` подтверждён без ошибок; *мелкая полировка: вылет `Measure` связан с Metal-шейдером `Jet.framework`*) |
| **Зарядка** | ✅ Работает | ADSP `PMIC_RTR_ADSP_APPS` + Xiaomi MCA GLINK (`USB_ICL=3A` / `CHG_CURRENT=3A`, `ibus=2.83 A`, чистый ток в батарею `+0.8–1.14 A`, детекция кабеля `< 500 мс` и анимация Dynamic Island), защита `SC8581` 14V OVP/OVPGATE + JEITA, USB-C PD 9V (`0x2101b`) и QC/HVDCP 9V (`0x2013`) с автооткатом на 5V |
| **Сервисы Apple ID** | ⏳ В плане | Вход в Apple ID, App Store, iCloud и сопутствующие сервисы (`AuthKit` / `FairPlay` / `Mescal` / `StoreKit` / `appstored`) |
| **Микрофон** | 🚧 В работе | Запись звука с микрофона (`WCD9378`) |
| **Модем и GPS** | ⏳ В плане | SM8735 MPSS / IPA / QMI LOC |
| **Сон и пробуждение** | ⏳ В плане | Полноценный suspend/resume для дисплея, ввода, GPU и беспроводных модулей |

---

## Показатели производительности

Измерено на реальном устройстве `onyx` в 180-секундных прогонах (`7 CPU`, `fb_hz=120`, `fb_scanout=1`, аппаратный UBWC 5.0 включён):

- **Частота кадров UI и Thermal/Power (180 с прогоны с UBWC 5.0 + динамическими governor’ами):**
  - **100.3 FPS** в движении (**69%** активных секунд ≥100 FPS, опоздавшие кадры снижены **`12.4% → 7.7%`**, `ubwc=171 578`)
  - **116.88–123.9 FPS** на пике при активной прокрутке и анимациях (`p50 < 9 мс`, `p95 < 10–15 мс`, `0` пауз)
  - **−56% расхода батареи** (`-1048 → -456 mA` в среднем, `+1326 mA` на зарядке), средняя температура SoC **76.4 °C** (вместо `85.9 °C`), полный возврат троттлинга в `0/17`
- **GPU и GMEM (`metal2vulkan` v2 + Turnip):**
  - **7 948–8 056** Metal/Vulkan сабмитов за 180 с, **8 271–8 536** прерываний GPU, **~73% on-chip GMEM** (`170 447 / 234 000` render-пассов, `sysmem_auto` всего **0.58%**), **0** зависаний GPU, **0** потерянных сабмитов, чистый Control Center и Liquid Glass
- **Камеры (`cam8=7` в `Camera.app`):**
  - Стабильные **30.0 FPS** на обеих камерах — задней **IMX882** (4096×3072 RAW10, `PrimaryScaler 14.8 ms`) и фронтальной **OV20B40** (2592×1944 RAW10, `PrimaryScaler 17.0 ms`), пропорции 1:1, **0** ошибок CRC/overflow
- **Стабильность:**
  - **0** паник ядра, **0** `SIGBUS`, **0** крашей `SpringBoard` / `backboardd`, **0** watchdog-событий, штатный возврат в `xnuloader`

---

## Дорожная карта

- [x] **Стадия 1 — Стабильная RAM-only база:** загрузка, ввод, стабильный RAMFS, штатный выход (`0` паник, `0` `SIGBUS`)
- [x] **Стадия 1.5 — Плавный UI (цель 40–50 FPS):** перевыполнена (`87.21` ср. / `121.9` пик FPS) за счёт APPS SMMU Direct Scanout, 7-ядерного SMP и чистых иконок
- [ ] **Стадия 2 — Перенос драйверов (в работе):** готовы **задняя и фронтальная камеры (30 FPS `Camera.app`)**, **датчики ADSP SSC (автоповорот, Компас, автояркость)**, **on-chip GMEM (~73%) и UBWC 5.0**, **верхний и нижний стереодинамики (`AW88261`) и звук в приложениях**, Wi-Fi 7, Bluetooth, ADSP, вибрация (`AW86927`), **зарядка (MCA + `SC8581` 14V OVP + PD/QC 9V + JEITA) и нативное «Состояние аккумулятора»**, батарея, подсветка, фонарик, Dynamic Island и статус-бар `Split828`, установщик `.ipa`, чистый Control Center и Liquid Glass (`m2v-v2`), **UFS и Dual Boot**; далее **сервисы Apple ID (App Store, iCloud и т.п.)**, **микрофон** и **модем**
- [ ] **Стадия 3 — Интеграция и релиз:** совместная нагрузка подсистем, сон/пробуждение, воспроизводимая сборка и публикация исходников
- [ ] **Стадия 4 — Финальная полировка 120 Гц / 120 FPS:** удержание 120 FPS, телеметрия frame-pacing, термо- и энергопрофили

---

## Правовая информация

- Проект предназначен исключительно для **исследовательских и образовательных целей**.
- В этом репозитории **не размещаются и не будут размещаться** проприетарные файлы Apple (IPSW, образы системных разделов, прошивки или закрытые бинарники).
- Все образы системы и прошивки устройства подготавливаются пользователем локально из файлов, которыми он законно владеет.

---

## Благодарности

Огромная и искренняя благодарность авторам и участникам проектов **[ios-hyper](https://github.com/melvincarroz/ios-hyper)** и **[ios-onyx](https://github.com/arbuxiktech/ios-onyx)** за колоссальный вклад в развитие запуска iOS/Darwin на устройствах Qualcomm Snapdragon! Без фундаментальной архитектуры `melvincarroz/ios-hyper` и без огромной практической работы `arbuxiktech/ios-onyx` по адаптации платформы SM8735 (`onyx`) этот порт на Redmi Turbo 4 Pro (Darwin 27.2 / iOS 27.2) развивался бы в разы медленнее. Благодаря их открытому коду, исследованиям железа и инженерным решениям удалось быстро перенести и оживить на нашей сборке поддержку Apple ID и App Store (`UniXNU/AppleAuthStore`), аппаратный микрофон WCD9378 через SoundWire и AudioReach SPF, стек модема SM8735 MPSS / IPA 5.5 с UFS 4.0, важные правки Turnip для Adreno 825 и таблицы сенсора OV08F. Отдельный респект за то, что делитесь наработками в open source — именно такие проекты двигают всё сообщество вперёд!

- **[ios-hyper (`melvincarroz/ios-hyper`)](https://github.com/melvincarroz/ios-hyper)** — фундаментальная архитектура Darwin 27 на Snapdragon, компоненты userland (`mg_extra`, установщик `.ipa`, `m2v`, ADSP/SPF, IPA/MPSS/QMI, референсы SM8850 / Adreno Gen8)
- **[ios-onyx (`arbuxiktech/ios-onyx`)](https://github.com/arbuxiktech/ios-onyx)** — адаптации под SM8735 / POCO F7 (`onyx`): интеграция `UniXNU/AppleAuthStore`, микрофон WCD9378 (`sm8735_mic.inc` + SPF), стек модема SM8735 MPSS / IPA 5.5 и UFS 4.0, правки Turnip для Adreno 825, таблицы сенсора OV08F
- **[HakiOS (`hakios-xnu-kernel`)](https://github.com/oosexgang/hakios-xnu-kernel)** — ядро XNU 12377.121.6, загрузчик, APFS и архитектура драйверов
- **Mesa / Freedreno Turnip** — открытый Vulkan-драйвер для Adreno 8xx
- **Apple Inc.** — открытое ядро XNU (APSL 2.0)
