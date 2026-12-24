# HakiOS — Darwin 27.2 (iOS 27.2) on Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`)

**English** · [Русский](README.ru.md)

> **Announcement:** Full source tree, device package, and build instructions are coming soon.
> This repository tracks the ongoing port of **Darwin 27.2 (`xnu-12377.121.6`, build `24B119`)** to **Xiaomi Redmi Turbo 4 Pro / POCO F7 (`onyx`, Qualcomm Snapdragon 8s Gen 4 / SM8735)** via **HakiOS**.

---

## Overview

**HakiOS for `onyx`** boots Apple's XNU kernel (`12377.121.6`) and a Darwin 27.2 / iOS 27.2 userland directly on the Redmi Turbo 4 Pro / POCO F7 hardware — **100% from RAM**.

- **Non-destructive (RAM-only):** Launched via `fastboot boot`; nothing is written to UFS flash. A reboot immediately returns the phone to Android.
- **Hardware-accelerated 120 Hz UI:** Full Metal-over-Vulkan (`metal2vulkan` + Mesa Turnip `arm64e PAC00` with on-chip GMEM) on **Adreno 825**, paired with **APPS SMMU Direct Scanout** on DPU v10.
- **Daily-usable test baseline:** **~28 s boot**, **up to 120–122 FPS** peak (`87.21 FPS` weighted moving average in the 180 s benchmark), **0 kernel panics**, **0 `SIGBUS`**, **0 UI crashes**, plus working **Wi-Fi 7**, **Bluetooth**, **stereo speakers**, **battery**, **brightness**, **flashlight**, **Dynamic Island**, and **`.ipa` app installation**.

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
| **Power & PMIC** | PMIC Arbiter v7 (`PMK8550` / `PMXR2230`), `TI BQ27Z561` fuel gauge |

---

## Current Status (Verified on Hardware — Dec 24, 2026)

| Subsystem | Status | Verified Details |
| --- | --- | --- |
| **XNU Kernel & SMP** | ✅ Working | 7 CPU cores active (Edge Scheduler), EPSS CPUfreq, RPMh DDR scaling, `kmem` VA 12 GB, RAMFS 256 MB submap, 0 panics / 0 `SIGBUS` |
| **Display & Scanout** | ✅ Working | DPU v10 `INTF_1` + APPS SMMU Direct Scanout (`flip_buffers=3`, 0 underruns, 0 flush timeouts), `fb_hz=120` |
| **GPU (Adreno 825)** | ✅ Working | Metal → Vulkan (`metal2vulkan`) → Turnip (`arm64e PAC00`, on-chip GMEM + `noubwc`), GIC SPI `332` IRQ, `GPU_SUBMIT_CMDS=512`, 0 GPU hangs, Liquid Glass & clean icons |
| **Touch & Buttons** | ✅ Working | Novatek `NT38771` THP gestures/scrolling, PMIC v7 Power & Vol± buttons |
| **Backlight** | ✅ Working | DSI v2.9 Command DMA (`backlight_dma=1`) + `AppleARMBacklight` Control Center brightness slider |
| **Thermal Control** | ✅ Working | TSENS 39/39, smooth multi-step throttling (`low_power_steps=3`) with 2-step recovery |
| **Wi-Fi 7** | ✅ Working | `WCN7750` (`ath12k`), scanning, WPA2 4-way handshake (`47 ms`), `BLOCK ACK 64`, IPv4/IPv6 DHCP, live Safari browsing (`35.88 MB` RX, 0 panics, clean stop `121 ms`) |
| **Bluetooth** | ✅ Working | `WCN7750` Orion UART (`bt=2`), firmware load, `bluetoothd` connected, live BLE scanning (`340+` LE reports / 30 s, Apple devices detected, 0 errors) |
| **ADSP & Stereo Speakers** | ✅ Working | Full 11-step ADSP boot & SPF/GPR link (`31 ms` clean stop), `LPAIF_VA` (`SD1`, 48 kHz I2S), dual `AW88261` (`0x34`/`0x35`, `SYSST=0x0311`), live iOS system sounds |
| **Battery** | ✅ Working | `TI BQ27Z561` over TLMM bitbang I2C (`@0x55`) — live SOC, voltage, current, temp & cycles in kernel and SpringBoard UI |
| **Flashlight / Torch** | ✅ Working | `PMXR2230` LED flash (`torch=3`) with multi-level brightness control & thermal protection |
| **`.ipa` App Installer** | ✅ Working | `installerd` + `libhakios-installer.dylib` (SpringBoard `+` & edit menu hooks) + `ldid` + automatic Metal/Vulkan GPU for installed `.ipa` apps (`metal_apps`) |
| **iOS UI Polish** | ✅ Working | Dynamic Island (`island=2868`, `13/13` hooks + `mg_extra`), Settings icons (`libhakios-iconagent.dylib`), Spotlight keyboard (`libhakios-spotlight.dylib`), clean Control Center |
| **Audio Input & Ringtones** | 🚧 In Progress | Ringtone preview validation in Settings; `WCD9378` microphone recording next |
| **Sensors (ADSP SSC)** | 🚧 In Progress | Orientation, ambient light, and proximity over active ADSP QRTR |
| **Haptics** | ⏳ Planned | `aw_haptic` (`5-005a`) vibration motor driver |
| **Cameras** | ⏳ Planned | SM8735 `camcc` / `csiphy` / `cam-ipe680` bring-up |
| **Native UFS Storage** | ⏳ Planned | Native `ufshc` driver (current build stays strictly RAM-only) |
| **Modem & GPS** | ⏳ Planned | SM8735 MPSS / IPA / QMI LOC |
| **System Sleep / Wake** | ⏳ Planned | Full suspend/resume across display, input, GPU, and wireless |

---

## Performance Highlights

Measured on real `onyx` hardware across 180-second sessions (`7 CPU`, `fb_hz=120`, `fb_scanout=1`, `tu_debug=noubwc`):

- **UI Frame Rate (`Onyx-base` 180 s benchmark):**
  - **87.21 FPS** weighted moving average across 107 windows (`7,024` moving frames / `80,543 ms`)
  - **102–121.9 FPS** peak in active scrolling and animations (`p50 < 9 ms`, `p95 < 10–15 ms`, `0` pauses)
- **GPU & GMEM (latest Stage 2 UI Perf + `.ipa` build):**
  - **7,948–8,056** Metal/Vulkan submits per 180 s, **8,271–8,536** GPU IRQs, **10,568** on-chip GMEM render passes, **0** GPU hangs, **0** dropped submits
- **Stability:**
  - **0** kernel panics, **0** `SIGBUS`, **0** `SpringBoard` / `backboardd` crashes, **0** service watchdogs, clean return to `xnuloader`

---

## Roadmap

- [x] **Stage 1 — Stable RAM-only Baseline:** Boot, input, RAMFS stability, clean exit (`0` panics, `0` `SIGBUS`)
- [x] **Stage 1.5 — Smooth UI Baseline (40–50 FPS target):** Exceeded at `87.21` avg / `121.9` peak FPS with APPS SMMU Direct Scanout, 7-core SMP, and clean icons
- [ ] **Stage 2 — Hardware Driver Bring-Up (In Progress):** Wi-Fi 7, Bluetooth, ADSP + Stereo Speakers, Battery, Backlight, Torch, Dynamic Island, `.ipa` Installer done; Sensors (SSC), Microphone, Haptics, Cameras, UFS, Modem next
- [ ] **Stage 3 — Integration & Release:** Multi-subsystem stress testing, sleep/wake, reproducible build & source release
- [ ] **Stage 4 — Final 120 Hz / 120 FPS Polish:** Sustained 120 FPS tuning, frame-pacing telemetry, thermal/power profiles

---

## Legal & Disclaimer

- This project is for **educational and research purposes only**.
- **No Apple proprietary files** (no IPSW, no system images, no firmware blobs, no private binaries) are or will be hosted in this repository.
- All device-specific firmware and OS images are prepared locally by the user from files they legally own.

---

## Credits

- **[HakiOS (`hakios-xnu-kernel`)](https://github.com/oosexgang/hakios-xnu-kernel)** — XNU 12377.121.6 kernel base, loader, APFS, and driver architecture
- **`ios-hyper`** — Darwin 27 userland components (`mg_extra`, `.ipa` installer, SM8850/Adreno Gen8 references)
- **Mesa / Freedreno Turnip** — Open-source Vulkan driver for Adreno 8xx
- **Apple Inc.** — Open-source XNU kernel (APSL 2.0)
