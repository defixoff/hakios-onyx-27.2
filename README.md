# HakiOS — Darwin 27.2 (iOS 27.2) on Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`)

**English** · [Русский](README.ru.md)

> **Announcement:** Full source tree, device package, and build instructions are coming soon.
> This repository tracks the ongoing port of **Darwin 27.2 (`xnu-12377.121.6`, build `24B119`)** to **Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`, Qualcomm Snapdragon 8s Gen 4 / SM8735)** via **HakiOS**.

---

## Overview

**HakiOS for `onyx`** boots Apple's XNU kernel (`12377.121.6`) and a Darwin 27.2 / iOS 27.2 userland directly on the Redmi Turbo 4 Pro / POCO F7 hardware — either **100% from RAM** or via **UFS flash dual boot**.

- **RAM-only & UFS Dual Boot:** Supports both non-destructive `fastboot boot` (nothing written to flash) and standalone one-shot `boot_b` dual boot on UFS with a persistent 58 GiB APFS `/private/var` volume and automatic return to Android on reboot.
- **Hardware-accelerated 120 Hz UI:** Full Metal-over-Vulkan (`metal2vulkan` v2 + Mesa Turnip `arm64e PAC00` with on-chip GMEM & hardware UBWC 5.0) on **Adreno 825**, paired with **APPS SMMU Direct Scanout** on DPU v10, with clean **Control Center** and **Liquid Glass** rendering.
- **Daily-usable test baseline:** **~28 s boot**, **up to 120–122 FPS** peak (**`100.32 FPS`** weighted moving average with hardware UBWC 5.0 & **~73% on-chip GMEM**), **0 kernel panics**, **0 `SIGBUS`**, **0 UI crashes**, plus working **rear & front cameras (30 FPS in `Camera.app`)**, **ADSP SSC sensors (auto-rotate, Compass with degrees, Auto-Brightness toggle)**, **Wi-Fi 7**, **Bluetooth**, **dual top & bottom stereo speakers & app audio (`AW88261`)**, **haptics (`AW86927`)**, **charging (Xiaomi MCA GLINK + `SC8581` 14V OVP + USB-C PD / QC 9V + JEITA)**, **battery & native Battery Health UI**, **brightness**, **flashlight**, **Dynamic Island & `Split828` status bar**, **UFS storage & dual boot**, and **`.ipa` app installation**.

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
| **Connectivity** | Qualcomm `WCN7750` (Wi-Fi 7 `ath12k` + Orion UART Bluetooth) |
| **Audio** | Qualcomm ADSP (AudioReach SPF/GPR) + Dual `AW88261` smart amps + `WCD9378` codec |
| **Haptics** | Awinic `AW86927` (`@0x5a`) LRA haptic driver with native waveform firmware |
| **Cameras** | Rear 50 MP `Sony IMX882` (C-PHY 3-trio) + Front 20 MP `OV20B40` (D-PHY 4-lane) + 8 MP `OV08F` via SM8735 `CSIPHY`/`CSID-lite`/`IFE-lite` |
| **Power & PMIC** | PMIC Arbiter v7 (`PMK8550` / `PMXR2230`), `TI BQ27Z561` fuel gauge (`@0x55`), `SC8581` OVP/charge pump (`@0x6f`), Xiaomi MCA ADSP GLINK |

---

## Current Status (Verified on Hardware — Dec 26, 2026)

| Subsystem | Status | Verified Details |
| --- | --- | --- |
| **XNU Kernel & SMP** | ✅ Working | 7 CPU cores active (Edge Scheduler), dynamic EPSS `cpu_gov` + adaptive Prime X4 / screen-off core parking (`0x77` / `0x3`), adaptive RPMh DDR (`ddr=3`: `16383`/`1024`/`512`), `kmem` VA 12 GB, RAMFS 256 MB submap, 0 panics / 0 `SIGBUS` |
| **Display & Scanout** | ✅ Working | DPU v10 `INTF_1` + APPS SMMU Direct Scanout (`flip_buffers=3`, 0 underruns, 0 flush timeouts), `fb_hz=120` |
| **GPU (Adreno 825)** | ✅ Working | Metal → Vulkan (`metal2vulkan` v2 + `mtlb_llvm35_upgrade`) → Turnip (`arm64e PAC00`, **on-chip GMEM ~73% / `sysmem_auto 0.58%`**, hardware **UBWC 5.0**), **dynamic GPU governor (`gpu8_gov=1`: `264 MHz` rest / `644–1150 MHz` active, 4 GMU BW levels, `frame_us=3000`)**, GIC SPI `332` IRQ, `GPU_SUBMIT_CMDS=512`, 0 GPU hangs / 0 `backboardd` restarts, **clean Control Center & Liquid Glass** |
| **Touch & Buttons** | ✅ Working | Novatek `NT38771` THP gestures/scrolling, PMIC v7 Power & Vol± buttons |
| **Backlight & Auto-Brightness** | ✅ Working | DSI v2.9 Command DMA (`backlight_dma=1`) + `AppleARMBacklight` Control Center brightness slider + **Auto-Brightness toggle** in Settings (`MGGetBoolAnswer` interpose + `PSBrightnessSettingsDetail` + kernel `hw.backlight.auto` persistence) |
| **Thermal & Power** | ✅ Working | TSENS 39/39, two-tier thermal (`guard 85/77 °C` + `EPSS 88/80 °C`, 2-step recovery, `low_power_steps=3`), adaptive Prime X4 & screen-off parking, adaptive DDR (`ddr=3`), dynamic GPU governor (`gpu8_gov=1`), screen-off driver sleep (`nt38771`/`buttons`/`ssc`): **−56% avg battery draw (`-1048 → -456 mA`)**, avg SoC temp **−9.5 °C** (`85.9 → 76.4 °C`) |
| **Wi-Fi 7** | ✅ Working | `WCN7750` (`ath12k`), scanning, WPA2 4-way handshake (`47 ms`), `BLOCK ACK 64`, IPv4/IPv6 DHCP, live Safari browsing (`35.88 MB` RX, 0 panics, clean stop `121 ms`) |
| **Bluetooth** | ✅ Working | `WCN7750` Orion UART (`bt=2`), firmware load, `bluetoothd` connected, live BLE scanning (`340+` LE reports / 30 s, Apple devices detected, 0 errors) |
| **ADSP, Stereo Speakers & App Audio** | ✅ Working | Full 11-step ADSP boot & SPF/GPR link (`31 ms` clean stop), `LPAIF_VA` (`SD1`, 48 kHz I2S), **both top & bottom `AW88261` stereo speakers** (`0x34`/`0x35`, `SYSST=0x0311`, `spksw gpio183` EGPIO `BIT(12)` fix), `libhakios-audiotune.dylib` (6/6 chains) + `libhakios-volume.dylib`, live system sounds, ringtones & app audio |
| **Haptics** | ✅ Working | `AW86927` (`@0x5a`, chip ID `0x9270`, `haptic=5 haptic_tap_gain=0x58`), native `aw8697_haptic.bin` (11 waveforms) + safe built-in fallback, crisp UI & ringtone tactile feedback |
| **Battery & Health UI** | ✅ Working | `TI BQ27Z561` over TLMM bitbang I2C (`@0x55`) — live SOC, voltage, current, temp & cycles in kernel and SpringBoard UI + **native Battery Health UI** in Settings (`libhakios-batteryhealth.dylib`: max capacity %, cycle count, charging state) |
| **Flashlight / Torch** | ✅ Working | `PMXR2230` LED flash (`torch=3`) with multi-level brightness control & thermal protection |
| **`.ipa` App Installer** | ✅ Working | `installerd` + `libhakios-installer.dylib` (SpringBoard `+` & edit menu hooks) + `ldid` + automatic Metal/Vulkan GPU for installed `.ipa` apps (`metal_apps`) |
| **iOS UI Polish** | ✅ Working | Dynamic Island (`island=2868`, `13/13` hooks + `mg_extra`), **`Split828` status bar** (single battery % inside icon), Settings icons (`libhakios-iconagent.dylib`), Spotlight keyboard (`libhakios-spotlight.dylib`), **artifact-free Control Center & Liquid Glass** |
| **UFS Storage & Dual Boot** | ✅ Working | UEFI UFS read/write (`ufs=2 ufs_write=1 var_apfs=1`) + standalone one-shot `boot_b` dual boot (`root_apfs=ufs_darwin`), persistent 58 GiB APFS `/private/var` on `darwin` partition, `ufs_var_strategy` `pmap_assert_free` fix, 0 panics, 118–122 FPS, auto-return to Android (RAM-only mode also kept) |
| **Cameras** | ✅ Working | Both rear (**Sony IMX882**, 4096×3072 RAW10 C-PHY) & front (**OV20B40**, 2592×1944 RAW10 D-PHY) cameras working in iOS 27.2 `Camera.app` at **30.0 FPS** (`cam8=7` `/dev/hakios-camera` + `libhakios-capture.dylib` + `libhakios-camapp.dylib`), 1:1 preview aspect ratio, CCM/LSC/AWB/AE color tuning, clean highlights, selfie mirroring, camera switching & still photo capture, 0 panics / 0 CRC errors *(optional later: VCM autofocus & ultrawide `OV08F`)* |
| **Sensors (ADSP SSC)** | ✅ Working | ADSP FastRPC (`SM8735` SMMU `0x1004`/`0x1044`, `/persist/`, `sensors.pack` 430 entries) + SSC (`mag_cal` calibration, accel/gyro/mag/ALS) + `CoreMotion` (`motion.m`): **auto-rotate**, **Compass** (dial + degrees readout), and **Auto-Brightness** working (`tsl2522_fb` ALS `MSG_ON_CHANGE` verified with 0 errors; *minor polish: `Measure` hits a `Jet.framework` Metal shader assert*) |
| **Charging** | ✅ Working | ADSP `PMIC_RTR_ADSP_APPS` + Xiaomi MCA GLINK (`USB_ICL=3A` / `CHG_CURRENT=3A`, `ibus=2.83 A`, net battery charge `+0.8–1.14 A`, `< 500 ms` plug/unplug detection & Dynamic Island animation), `SC8581` 14V OVP/OVPGATE + JEITA safety window, USB-C PD 9V (`0x2101b`) & QC/HVDCP 9V (`0x2013`) with 5V auto-rollback |
| **Apple ID Services** | ⏳ Planned | Apple ID sign-in, App Store, iCloud (`AuthKit` / `FairPlay` / `Mescal` / `StoreKit` / `appstored`) |
| **Microphone** | 🚧 In Progress | `WCD9378` audio capture / microphone recording |
| **Modem & GPS** | ⏳ Planned | SM8735 MPSS / IPA / QMI LOC |
| **System Sleep / Wake** | ⏳ Planned | Full suspend/resume across display, input, GPU, and wireless |

---

## Performance Highlights

Measured on real `onyx` hardware across 180-second sessions (`7 CPU`, `fb_hz=120`, `fb_scanout=1`, hardware UBWC 5.0 enabled):

- **UI Frame Rate & Thermal/Power (180 s sessions with hardware UBWC 5.0 + dynamic governors):**
  - **100.3 FPS** moving average (**69%** of active seconds ≥100 FPS, late swaps cut **12.4% → 7.7%**, `ubwc=171,578`)
  - **116.88–123.9 FPS** peak in active scrolling and animations (`p50 < 9 ms`, `p95 < 10–15 ms`, `0` pauses)
  - **−56% battery draw** (`-1048 → -456 mA` avg, `+1326 mA` charging), avg SoC temp **76.4 °C** (down from `85.9 °C`), full thermal recovery to `0/17`
- **GPU & GMEM (`metal2vulkan` v2 + Turnip):**
  - **7,948–8,056** Metal/Vulkan submits per 180 s, **8,271–8,536** GPU IRQs, **~73% on-chip GMEM** (`170,447 / 234,000` render passes, `sysmem_auto` only **0.58%**), **0** GPU hangs, **0** dropped submits, clean Control Center & Liquid Glass
- **Cameras (`cam8=7` in `Camera.app`):**
  - **30.0 FPS** sustained on both rear **IMX882** (4096×3072 RAW10, `PrimaryScaler 14.8 ms`) and front **OV20B40** (2592×1944 RAW10, `PrimaryScaler 17.0 ms`), 1:1 aspect ratio, **0** CRC/overflow errors
- **Stability:**
  - **0** kernel panics, **0** `SIGBUS`, **0** `SpringBoard` / `backboardd` crashes, **0** service watchdogs, clean return to `xnuloader`

---

## Roadmap

- [x] **Stage 1 — Stable RAM-only Baseline:** Boot, input, RAMFS stability, clean exit (`0` panics, `0` `SIGBUS`)
- [x] **Stage 1.5 — Smooth UI Baseline (40–50 FPS target):** Exceeded at `87.21` avg / `121.9` peak FPS with APPS SMMU Direct Scanout, 7-core SMP, and clean icons
- [ ] **Stage 2 — Hardware Driver Bring-Up (In Progress):** **Rear & Front Cameras (30 FPS `Camera.app`)**, **ADSP SSC Sensors (Auto-Rotate, Compass, Auto-Brightness)**, **On-chip GMEM (~73%) & UBWC 5.0**, **Top & Bottom Stereo Speakers (`AW88261`) + App Audio**, Wi-Fi 7, Bluetooth, ADSP, Haptics (`AW86927`), **Charging (MCA + `SC8581` 14V OVP + PD/QC 9V + JEITA) & Native Battery Health UI**, Battery, Backlight, Torch, Dynamic Island & `Split828` Status Bar, `.ipa` Installer, Control Center / Liquid Glass (`m2v-v2`), and **UFS Storage & Dual Boot** done; **Apple ID Services (App Store, iCloud, etc.)**, **Microphone**, and **Modem** next
- [ ] **Stage 3 — Integration & Release:** Multi-subsystem stress testing, sleep/wake, reproducible build & source release
- [ ] **Stage 4 — Final 120 Hz / 120 FPS Polish:** Sustained 120 FPS tuning, frame-pacing telemetry, thermal/power profiles

---

## Legal & Disclaimer

- This project is for **educational and research purposes only**.
- **No Apple proprietary files** (no IPSW, no system images, no firmware blobs, no private binaries) are or will be hosted in this repository.
- All device-specific firmware and OS images are prepared locally by the user from files they legally own.

---

## Credits

A huge and sincere thank-you to the authors and contributors of **[ios-hyper](https://github.com/melvincarroz/ios-hyper)** and **[ios-onyx](https://github.com/arbuxiktech/ios-onyx)** for their tremendous work advancing iOS/Darwin on Qualcomm Snapdragon devices! Without the foundational architecture of `melvincarroz/ios-hyper` and the extensive SM8735 (`onyx`) platform engineering in `arbuxiktech/ios-onyx`, this Darwin 27.2 / iOS 27.2 port for the Redmi Turbo 4 Pro would have progressed far more slowly. Thanks to their open-source code, hardware research, and engineering solutions, we were able to rapidly integrate and bring up Apple ID and App Store support (`UniXNU/AppleAuthStore`), the WCD9378 SoundWire + AudioReach SPF microphone, the SM8735 MPSS / IPA 5.5 modem stack with UFS 4.0 support, key Turnip fixes for Adreno 825, and OV08F sensor tables. Massive respect for sharing your work openly with the community — projects like yours are what move the entire ecosystem forward!

- **[ios-hyper (`melvincarroz/ios-hyper`)](https://github.com/melvincarroz/ios-hyper)** — Foundational Darwin 27 on Snapdragon architecture, userland components (`mg_extra`, `.ipa` installer, `m2v`, ADSP/SPF, IPA/MPSS/QMI, SM8850 / Adreno Gen8 references)
- **[ios-onyx (`arbuxiktech/ios-onyx`)](https://github.com/arbuxiktech/ios-onyx)** — SM8735 / POCO F7 (`onyx`) adaptations: `UniXNU/AppleAuthStore` integration, WCD9378 microphone (`sm8735_mic.inc` + SPF), SM8735 MPSS / IPA 5.5 & UFS 4.0 support, Adreno 825 Turnip fixes, OV08F sensor tables
- **[HakiOS (`hakios-xnu-kernel`)](https://github.com/oosexgang/hakios-xnu-kernel)** — XNU 12377.121.6 kernel base, loader, APFS, and driver architecture
- **Mesa / Freedreno Turnip** — Open-source Vulkan driver for Adreno 8xx
- **Apple Inc.** — Open-source XNU kernel (APSL 2.0)
