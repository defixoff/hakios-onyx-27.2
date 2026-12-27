# HakiOS — Darwin 27.2 (iOS 27.2) on Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`)

**English** · [Русский](README.ru.md)

> **It works! Full source tree, `onyx` device package, U-Boot board/DTS files, and build instructions are published.**
> This repository contains the working port of **Darwin 27.2 (`xnu-12377.121.6`, build `24B119`)** to **Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`, Qualcomm Snapdragon 8s Gen 4 / SM8735)** via **HakiOS**.

---

## Overview

**HakiOS for `onyx`** boots Apple's XNU kernel (`12377.121.6`) and a Darwin 27.2 / iOS 27.2 userland directly on the Redmi Turbo 4 Pro / POCO F7 hardware — either **100% from RAM** or via **UFS flash dual boot**.

- **Everything core works on real hardware:** **~28 s boot**, **100.3 FPS average / up to 120–122 FPS peak** with hardware **UBWC 5.0** and **~73% on-chip GMEM**, **0 kernel panics**, **0 `SIGBUS`**, **0 UI / ADSP / `AegirPoster` crashes**, plus working **cellular modem (LTE/UMTS, SIM, IMEI)**, **incoming & outgoing voice calls with zero echo** (hardware **Qualcomm Fluence SMECNS v2** AEC/NS dynamically loaded into `audiopd` via FastRPC + TrustZone remote heap, far-end `EC_REF`, and clean **earpiece ↔ speakerphone switching**), **SMS & USSD (`*100#`)**, **status bar cellular & Wi-Fi signal bars**, **App Store & Apple ID** (`UniXNU/AppleAuthStore` + `sapd` Mescal + `unixnu-anisetted`), **rear & front cameras (30 FPS in `Camera.app`)**, **dual microphones (`WCD9378` + Voice Memos)**, **dual top & bottom stereo speakers (`AW88261`) & 85 local iOS ringtones**, **ADSP SSC sensors (auto-rotate, Compass with degrees, Auto-Brightness)**, **Wi-Fi 7**, **Bluetooth**, **haptics (`AW86927`)**, **charging (Xiaomi MCA GLINK + `SC8581` 14V OVP + USB-C PD/QC 9V + JEITA)**, **native Battery Health UI**, **backlight**, **flashlight**, **Dynamic Island & `Split828` status bar**, **UFS dual boot**, and **`.ipa` app installation**.
- **RAM-only & UFS Dual Boot (no size limits):** Supports both non-destructive `fastboot boot` (nothing written to flash; **128 MiB XNUP payload** and **>4 GiB `system.apfs`** via `oem ramdisk append`) and standalone one-shot `boot_b` dual boot on UFS with a persistent 58 GiB APFS `/private/var` volume and automatic return to Android on reboot.
- **Complete U-Boot & board tree included:** Includes `arch/arm64/boot/dts/onyx/`, `devices/onyx/u-boot/files/{board,configs,drivers,dts}`, `devices/onyx/u-boot/install.env`, `devices/onyx/prebuilt/{device-tree.dtb,mkbootimg.py}`, and `tools/mkubootimg.py` so `onyx-boot.img` can be built cleanly from source.

### Boot Chain

```text
ABL (fastboot boot onyx-boot.img)
  └─► HakiOS U-Boot (onyx)
        └─► xnuloader (EFI)
              └─► XNU 12377.121.6 (Darwin 27.2)
                    └─► launchd ─► backboardd ─► SpringBoard (iOS 27.2 / 24B119)
```

---

## Target Hardware

| Component | Hardware on `onyx` |
| --- | --- |
| **Device** | Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`) |
| **SoC** | Qualcomm Snapdragon 8s Gen 4 (`SM8735` / `TUNA-1-AB`) — 7× Cortex-A720 + 1× Cortex-X4 |
| **GPU** | Qualcomm Adreno 825 (`gen8_6_0`) |
| **Display** | 1280×2772 @ 120 Hz DSC video-mode OLED (`o10u`), DPU v10 `INTF_1` + QSEED4 v3.4 |
| **Touchscreen** | Novatek `NT38771` THP (SPI) |
| **Connectivity** | Qualcomm `WCN7750` (Wi-Fi 7 `ath12k` + Orion UART Bluetooth), SM8735 MPSS Cellular Modem + QMI LOC |
| **Audio** | Qualcomm ADSP (AudioReach SPF/GPR + FastRPC `audiopd` Fluence SMECNS v2) + Dual `AW88261` smart amps + Dual `WCD9378` microphones |
| **Haptics** | Awinic `AW86927` (`@0x5a`) LRA haptic driver with native waveform firmware |
| **Cameras** | Rear 50 MP `Sony IMX882` (C-PHY 3-trio) + Front 20 MP `OV20B40` (D-PHY 4-lane) + 8 MP `OV08F` via SM8735 `CSIPHY`/`CSID-lite`/`IFE-lite` |
| **Power & PMIC** | PMIC Arbiter v7 (`PMK8550` / `PMXR2230`), `TI BQ27Z561` fuel gauge (`@0x55`), `SC8581` OVP/charge pump (`@0x6f`), Xiaomi MCA ADSP GLINK |

---

## Current Status (Verified on Hardware — Dec 27, 2026)

| Subsystem | Status | Verified Details |
| --- | --- | --- |
| **XNU Kernel & SMP** | ✅ Working | 7 CPU cores active (Edge Scheduler), dynamic EPSS `cpu_gov` + adaptive Prime X4 / screen-off core parking (`0x77` / `0x3`), adaptive RPMh DDR (`ddr=3`: `16383`/`1024`/`512`), `kmem` VA 12 GB, RAMFS 256 MB submap, 0 panics / 0 `SIGBUS` |
| **Bootloader & Limits** | ✅ Working | `onyx-boot.img` (HakiOS U-Boot + `xnuloader`), **128 MiB XNUP payload** (127 MiB usable), **>4 GiB `system.apfs`** via `oem ramdisk append` |
| **Display & Scanout** | ✅ Working | DPU v10 `INTF_1` + APPS SMMU Direct Scanout (`flip_buffers=3`, 0 underruns, 0 flush timeouts), `fb_hz=120` |
| **GPU (Adreno 825)** | ✅ Working | Metal → Vulkan (`metal2vulkan` v2 + `mtlb_llvm35_upgrade`) → Turnip (`arm64e PAC00`, **on-chip GMEM ~73%**, hardware **UBWC 5.0**), dynamic GPU governor (`gpu8_gov=1`: `264–1150 MHz`), GIC SPI `332` IRQ, `GPU_SUBMIT_CMDS=512`, **clean Control Center & Liquid Glass**, 0 `AegirPoster` crashes |
| **Touch & Buttons** | ✅ Working | Novatek `NT38771` THP gestures/scrolling, PMIC v7 Power & Vol± buttons |
| **Backlight & Auto-Brightness** | ✅ Working | DSI v2.9 Command DMA (`backlight_dma=1`) + `AppleARMBacklight` Control Center slider + **Auto-Brightness toggle** in Settings (`hw.backlight.auto`) |
| **Thermal & Power** | ✅ Working | TSENS 39/39, two-tier thermal (`guard 75/67 °C` + `EPSS 78/70 °C`), adaptive Prime X4 & screen-off parking, adaptive DDR (`ddr=3`), dynamic GPU governor, screen-off driver sleep: **70–77 °C** under full Wi-Fi + LTE + BT + UI load, **−56% average battery draw** |
| **Wi-Fi 7** | ✅ Working | `WCN7750` (`ath12k`), scanning, WPA2 4-way handshake (`47 ms`), `BLOCK ACK 64`, DHCP IPv4/IPv6, Safari internet, clean stop (`121 ms`) |
| **Bluetooth** | ✅ Working | `WCN7750` Orion UART (`bt=2`), firmware download, `bluetoothd` connected, live BLE scanning (`340+` LE reports / 30 s, Apple devices heard, 0 errors) |
| **Cellular Modem, Voice Calls, SMS & USSD** | ✅ Working | SM8735 MPSS (`mpss_sm8735.h`), SIM `READY`, LTE/UMTS registration, IMEI, **status bar signal & Wi-Fi bars**, **USSD (`*100#`)**, **SMS send/receive**, **crystal-clear incoming & outgoing voice calls with zero echo** — hardware **Qualcomm Fluence SMECNS v2** (`smecns_v2_module_fvxiii.so.1`) dynamically loaded into `audiopd` over FastRPC (`INIT_CREATE_STATIC` + TrustZone-assigned 8 MB remote heap at `0xec000000`) with far-end `EC_REF`, VCPM persistent calibration, and live **earpiece ↔ speakerphone switching**. *(Cellular data `cell_data=1` / IPA v5.5 disabled for now pending SM8735 IPA Assert fix)* |
| **GPS / Location** | ✅ Working | QMI LOC service active on MPSS (`ENGINE LOCK DONE`) + `libhakios-gnss.dylib` / `libhakios-locationd.dylib` |
| **App Store & Apple ID** | ✅ Working | `UniXNU/AppleAuthStore` (`libunixnu_apple_auth_store.dylib`), `sapd` Mescal signer (`127.0.0.1:8099`), `unixnu-anisetted` (`127.0.0.1:6969`) with GSA UTC clock sync & `RemoteUIController` completion block fix |
| **ADSP, Stereo Speakers, Ringtones & Microphones** | ✅ Working | 11-step ADSP + SPF/GPR + FastRPC `audiopd`, `LPAIF_VA` (`SD1`, 48 kHz I2S), **top & bottom `AW88261` stereo speakers**, `libhakios-audiotune.dylib` + `libhakios-volume.dylib`, **85 local iOS 27.2 ringtones** (`/Library/Ringtones`), and **dual `WCD9378` microphones** (`adsp_mic_ios=2`, SoundWire v2 + Voice Memos) |
| **Haptics & Flashlight** | ✅ Working | `AW86927` (`@0x5a`) with native waveform firmware (`haptic=5`); `PMXR2230` LED torch (`torch=3`) with thermal protection |
| **Battery, Charging & Battery Health UI** | ✅ Working | `TI BQ27Z561` fuel gauge (`@0x55`), native **Battery Health UI** (`libhakios-batteryhealth.dylib`), Xiaomi MCA GLINK charging (`3A` ICL/FCC, `ibus=2.83 A`, net `+0.8–1.14 A`), `SC8581` 14V OVP + JEITA + USB-C PD/QC 9V |
| **Cameras** | ✅ Working | Rear **50 MP Sony IMX882** (C-PHY) & front **20 MP OV20B40** (D-PHY) in iOS 27.2 `Camera.app` at **30.0 FPS** (`cam8=7`), 1:1 aspect ratio, CCM/LSC/AWB/AE, selfie mirroring, camera switching & still capture, 0 CRC errors |
| **Sensors (ADSP SSC)** | ✅ Working | ADSP FastRPC + SSC (`sensors.pack`, `mag_cal`) + `CoreMotion`: **auto-rotate**, **Compass** (dial + degrees), and **Auto-Brightness** |
| **`.ipa` Installer & UI Polish** | ✅ Working | `installerd` + `libhakios-installer.dylib` + `ldid` + auto Metal/Vulkan for installed apps; Dynamic Island (`island=2868`), `Split828` status bar, Settings icons, Spotlight keyboard |
| **UFS Storage & Dual Boot** | ✅ Working | UEFI UFS read/write (`ufs=2 ufs_write=1 var_apfs=1`) + standalone one-shot `boot_b` dual boot with persistent 58 GiB APFS `/private/var` and auto-return to Android |

---

## Quick Build & RAM-Only Boot

> **Prerequisites:** Linux / WSL2 (`Ubuntu`, x86_64) with `clang`, `lld`, `aarch64-linux-gnu-gcc`, `python3`, `fastboot`, Theos iOS 16.5 SDK/toolchain, and your own legally obtained iOS 27.2 (`24B119`) IPSW + device firmware extracted from your phone.

### 1. Build `onyx-boot.img` (HakiOS U-Boot for `onyx`)

All `onyx` U-Boot board, DTS, UFS, defconfig, and prebuilt DTB files are included in `devices/onyx/`:
- `devices/onyx/u-boot/files/configs/hakios_onyx_defconfig`
- `devices/onyx/u-boot/files/board/qualcomm/hakios-onyx.env`
- `devices/onyx/u-boot/files/dts/upstream/src/arm64/qcom/sm8735-onyx.dts`
- `devices/onyx/u-boot/files/drivers/ufs/{ufs-qcom.c,ufs-uclass.c,ufs.h}`
- `devices/onyx/u-boot/install.env`
- `devices/onyx/prebuilt/{device-tree.dtb,mkbootimg.py}`

Clone `hakios-uefi` (pinned commit `1c65228`), copy the `onyx` U-Boot files, build U-Boot, and pack `onyx-boot.img`:

```bash
git clone https://github.com/oosexgang/hakios-uefi.git uefi
git -C uefi checkout 1c65228
cp -a devices/onyx/u-boot/files/* uefi/u-boot/files/
uefi/u-boot/apply.sh onyx
uefi/u-boot/build.sh onyx
python3 tools/mkubootimg.py -d onyx -o onyx-boot.img
```

### 2. Build `hakios-kernel` (XNU 12377.121.6 for `onyx`)

```bash
BOARD=onyx bash kernel/build.sh
```

### 3. Build `system.apfs` (with 85 local ringtones + `rb-sa-ci` + `sapd`) and `root.apfs`

```bash
# Unpack your iOS 27.2 (24B119) IPSW first (darwin/tools/unpack.sh)
BOARD=onyx ONYX_RAM_PROFILE=rb-sa-ci IOS=/path/to/darwin27-24B119 \
  LAUNCHDAEMONS=/path/to/darwin27-24B119/jobs26 \
  SAPD_DIR=/path/to/sapd-build \
  python3 darwin/tools/mkimage26.py --prune system.apfs
```

### 4. Boot in RAM-Only Mode

```bash
fastboot boot onyx-boot.img
# Wait for xnuloader fastboot, then stage system.apfs and payload.bin (hakios-kernel + root.apfs + cmdline)
./boot-onyx-d27.ps1 -Kernel ./hakios-kernel -Root ./root.apfs -SessionSec 180
```

---

## Legal & Disclaimer

- This project is for **educational and research purposes only**.
- **No Apple proprietary files** (no IPSW, no system images, no firmware blobs, no private binaries) are hosted in this repository.
- All device-specific firmware and OS images are prepared locally by the user from files they legally own.

---

## Credits

A huge and sincere thank-you to the authors and contributors of **[ios-hyper](https://github.com/melvincarroz/ios-hyper)** and **[ios-onyx](https://github.com/arbuxiktech/ios-onyx)** for their tremendous work advancing iOS/Darwin on Qualcomm Snapdragon devices! Without the foundational architecture of `melvincarroz/ios-hyper` and the extensive SM8735 (`onyx`) platform engineering in `arbuxiktech/ios-onyx`, this Darwin 27.2 / iOS 27.2 port for the Redmi Turbo 4 Pro would have progressed far more slowly. Massive respect for sharing your work openly with the community!

- **[ios-hyper (`melvincarroz/ios-hyper`)](https://github.com/melvincarroz/ios-hyper)** — Foundational Darwin 27 on Snapdragon architecture, userland components (`mg_extra`, `.ipa` installer, `m2v`, ADSP/SPF, VCPM voice calibration tools, IPA/MPSS/QMI, SM8850 / Adreno Gen8 references)
- **[ios-onyx (`arbuxiktech/ios-onyx`)](https://github.com/arbuxiktech/ios-onyx)** — SM8735 / POCO F7 (`onyx`) adaptations: `UniXNU/AppleAuthStore` integration, WCD9378 microphone (`sm8735_mic.inc` + SPF), SM8735 MPSS / IPA 5.5 & UFS 4.0 support, Adreno 825 Turnip fixes, OV08F sensor tables
- **[HakiOS (`hakios-xnu-kernel`)](https://github.com/oosexgang/hakios-xnu-kernel)** — XNU 12377.121.6 kernel base, loader, APFS, and driver architecture
- **Mesa / Freedreno Turnip** — Open-source Vulkan driver for Adreno 8xx
- **Apple Inc.** — Open-source XNU kernel (APSL 2.0)
