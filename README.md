<div align="center">

<img src="docs/cover.png" alt="War of the Monsters — Official PS2 Cover" width="360" />

# War of the Monsters — Native Android Port (ARM64)

**English** • [Español](README.es.md) • [Português (BR)](README.pt-BR.md)

**Static Ahead-of-Time (AOT) recompilation of *War of the Monsters* (PS2) running natively on Android `arm64-v8a` — hardware-accelerated OpenGL ES rendering, native MPEG-2 FMV cutscenes, NTSC-U & PAL disc support, Kaiju-themed touch HUD with unified `ULTI` selector, and full controller support.**

[![Platform](https://img.shields.io/badge/Platform-Android%207.0%2B%20(ARM64)-3DDC84?style=for-the-badge&logo=android&logoColor=white)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases)
[![Release](https://img.shields.io/badge/Release-v1.3.0-E84435?style=for-the-badge&logo=github)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/moralesrenzo31-dot/WarOfTheMonsters-Android/total?style=for-the-badge&color=2EA043)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases)
[![Architecture](https://img.shields.io/badge/ABI-arm64--v8a%20%2B%20NEON-E5A93C?style=for-the-badge)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android)
[![Discussions](https://img.shields.io/badge/Community-Discussions-7B61FF?style=for-the-badge&logo=github)](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/discussions)

[**Download APK (Releases)**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest) • [Screenshots](#screenshots-on-android) • [Tested Devices](#tested-devices--community-compatibility) • [Key Features](#key-features) • [Quick Install](#quick-install) • [FAQ](#faq) • [Build from Source](#build-from-source)

</div>

---

> **Legal Notice:** This repository **does NOT contain** any copyrighted files from Sony Computer Entertainment or Incognito Entertainment (no ISOs, BIOS, `SCUS_971.97` ELF executables, or game assets are included). You must supply your own legally obtained PS2 `.iso` copy of *War of the Monsters*.

---

## Screenshots on Android

Real gameplay captured on a **POCO F5 Pro** (Snapdragon 8+ Gen 1) running natively at 60 FPS:

| Main Menu (Drive-In with FMV) | Monster Select |
| :---: | :---: |
| ![Main Menu](docs/screenshots/01_main_menu_drivein.jpg) | ![Monster Select](docs/screenshots/02_character_select_congar.jpg) |

| Save Files (Adventure Mode) | Unlockables & Battle Tokens |
| :---: | :---: |
| ![Save Files](docs/screenshots/03_save_files_adventure.jpg) | ![Unlockables](docs/screenshots/04_monster_unlocks.jpg) |

| Combat in Tsunopolis (Building Climbing) | Ocean Pier Battle (NEON Smoke Effects) |
| :---: | :---: |
| ![Tsunopolis Combat](docs/screenshots/05_gameplay_tsunopolis_climb.jpg) | ![Ocean Pier Combat](docs/screenshots/06_gameplay_ocean_pier.jpg) |

| Aerial Rooftop View |
| :---: |
| ![Aerial Rooftop View](docs/screenshots/07_gameplay_rooftop_view.jpg) |

---

## Tested Devices & Community Compatibility

Help expand this list! We are actively looking for real-world tests on **MediaTek Dimensity / Helio**, **Samsung Exynos (Mali / Xclipse)**, **Google Tensor**, budget phones, and **Android gaming handhelds** (Retroid, Odin, Anbernic, etc.).

| Device | SoC / GPU | Android | Tested Settings | Reported Performance | Status |
| :--- | :--- | :---: | :--- | :--- | :---: |
| **POCO F5 Pro** | Snapdragon 8+ Gen 1 (Adreno 730) | Android 15 (HyperOS) | 540p–720p, 60 FPS, Shadows On, FX Optimized | Locked **60 FPS** in combat (~38 °C, ~32% GPU load); smooth in 4-monster ULTI brawls | Verified |
| **Xiaomi Redmi Note 13 Pro 5G** | Snapdragon 7s Gen 2 (Adreno 710) | Android 14/15 | 360p / 540p (Shadows) / 1080p | Steady **60 FPS** in Adventure & standard fights (`v1.2.0` 2h+ session; `v1.3.0` adds heavy CPU optimizations for 4–7 CPU brawls) | Verified |

> **Tried it on your phone or handheld?**
> 👉 [**Submit Your Device Test Report (30 sec)**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/issues/new?template=device-report.yml) — or join [**GitHub Discussions**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/discussions) to share gameplay clips, HUD layouts, and suggestions. If you enjoy the port, giving the repo a **Star** helps more players discover and test it!

---

## Key Features

- **Native Static Recompilation (`arm64-v8a` Release `-O3`):** Not a PS2 emulator. The Emotion Engine MIPS binary is statically recompiled into native C++20 running on a dedicated lightweight runtime without GS/VU1/VIF1 emulation (`PS2X_HW_EMU=0`), paired with `EeSchedulerGame` and native C++ VU0 microcode.
- **Engineered for 4-Monster Brawls, Simultaneous Ultimates & Building Destruction (v1.3.0):**
  - **Zero dead PS2 VU1 overhead on the EE thread:** Skips redundant PS2-only shadow traversals and lens-flare Z-readbacks (`hierShadow`, `psObjectCull`), paired with adaptive source-level particle throttling (in `Optimized` FX mode) and surgical FX memory copies.
  - **Accelerated GPU & Multi-Core CPU Rendering (`VtxStream` + `JobPool`):** Pre-composed bone skinning matrices, pre-transformed directional lighting, a 1-shadow-silhouette-per-frame rebuild budget with separable blur, close-up overdraw control for ultimates/arcs/rubble, and a discard-free opaque shader (Early-Z / LRZ on Adreno & Mali).
  - **True 60 Hz display pacing** on 90/120 Hz AMOLED panels (including HyperOS/MIUI display mode reinforcement in `GameActivity` + `eglSwapInterval`), **ARM64 NEON (`sse2neon`)** acceleration, and an in-launcher **Particles / Explosions (`Optimized` vs `Full PS2`)** toggle.
- **Widescreen Launcher, Live Pause/Resume & Optional Mods (v1.3.0):**
  - 2-column landscape dashboard with live pause/resume (**`▶ RESUME GAME`** without restarting), **✕ EXIT** button, **3 One-Tap Presets** (*Mid-Range / Max FPS*, *Balanced*, *Ultra Quality*), live **`FPS | ms`** overlay, log export, and full **English / Español / Português-BR** UI.
  - **Non-Destructive `Unlock All (100%)` Toggle (`MODS & UNLOCKS`):** Instantly unlock every monster, skin, arena, and minigame in memory (even live on resume) without overwriting or touching your real `save.json` Adventure progression.
  - **Continuous Touch Camera Sensitivity Slider (`0.3x – 4.0x`, `0.1x` steps)** with direct 1:1 swipe camera control.
- **NTSC-U (`SCUS_971.97`) & PAL (`SCES_512.24`) Support:**
  - Multi-layer `IE\x03\x04` decompressor supporting nested stored/deflate streams used in PAL editions for stage loads, comic covers, and textures.
  - Automatic `.PSS` FMV video mapping for European PAL discs.
- **Full Native FMV Cutscenes (`.PSS`):** Built-in native MPEG-2 video decoder (`libmpeg2`) for intros, story cutscenes, and the live Drive-In theater screen.
- **Kaiju-Themed Minimalist Touch HUD + Unified `ULTI` Selector + Gamepads (v1.3.0):**
  - **Unified `ULTI` radial selector:** A single radioactive hexagonal button opens **`SPECIAL` (`□+✕`)** to the left and **`ROAR` (`△+○`)** to the right (works via both press-and-slide and quick tap-to-open), keeping the combat screen clean.
  - **1950s Atomic Kaiju aesthetic:** Distinct action silhouettes, vector PlayStation button chips, stylized radar thumbstick, dedicated lock-on (**R1**), and block (**L1**).
  - Real-time **`EDIT HUD`** mode to drag, scale every button independently (including the top `MENU`/`HIDE`/`EDIT` dock), and adjust opacity (persisted in `hud_layout.ini`).
  - Native **Bluetooth / USB controller** support with an option to hide the touch overlay.
- **Complete Adventure Mode & Unlockables Persistence:** Native save support for story progress, battle tokens, skins, stages, and minigames.

---

## Quick Install

1. Download **`WarOfTheMonsters-Native.apk`** from the [**Releases**](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/releases/latest) page.
2. Install the APK on your Android device (**Android 7.0+**, **64-bit `arm64-v8a`**).
3. Open the app and tap **SELECT ISO** to pick your own legal *War of the Monsters* PS2 disc image (`.iso`, `.zip`, `.bin`, or `.cso` — **NTSC-U** or **PAL**).
4. *(Optional)* Open the **SETTINGS** tab or tap one of the **3 One-Tap Presets**:
   - **Flagship (Snapdragon 8 Gen 1 / 8+ Gen 1 / 8 Gen 2+):** `720p (HD)`, `60 FPS`, Particles `Optimized` (or `Full PS2`), Interpolation `Off (No Lag)`.
   - **Mid-Range:** `540p (Balanced)`, `60 FPS`, Particles `Optimized`, Texture Filter `Bilinear (Fast)`.
   - **Entry-Level / Battery Saver:** `360p (Low)` or `448p (PS2)`, `30` or `60 FPS`, Particles `Optimized`, Shadows `Off`.
5. Tap **PLAY** and smash the city.

---

## FAQ

- **Is this a PS2 emulator (like AetherSX2 / NetherSX2)?**
  No. This is a **native ARM64 static recompilation (`PS2Recomp`)** — the game code runs directly as compiled C++20 on your Android CPU with a dedicated native OpenGL ES renderer, **no PS2 BIOS required**, and much lower battery/heat usage than software emulation.
- **Which disc formats and regions work?**
  `.iso`, `.bin`, `.cso`, and `.zip` images of both **NTSC-U (`SCUS_971.97`)** and **PAL (`SCES_512.24`)** editions (including full MPEG-2 `.PSS` cutscenes).
- **Does it run on MediaTek Dimensity, Samsung Exynos, Google Tensor, or Android handhelds (Retroid, Odin, Anbernic)?**
  Yes — any 64-bit (`arm64-v8a`) Android 7.0+ device with OpenGL ES. Please [submit a 30-second Device Report](https://github.com/moralesrenzo31-dot/WarOfTheMonsters-Android/issues/new?template=device-report.yml) so we can add your device to the compatibility table and tune GPU/CPU defaults for Mali/Xclipse/Adreno.
- **How do I keep high FPS during 4-monster ULTI & building destruction brawls?**
  Keep **Particles / Explosions** on **`Optimized`** and use **`540p`** (mid-range) or **`720p`** (flagship).
- **Does `Unlock All (100%)` overwrite my Adventure Mode save?**
  No. It works purely as a reversible memory overlay; disabling it restores your exact `save.json` progress untouched.

---

## Repository Layout

```text
WarOfTheMonsters-Android/
├── PS2Recomp/                        # Native Android runtime, Gradle project, touch HUD, OpenGL ES & libmpeg2
│   ├── android/                      # Android Studio / Gradle project (LauncherActivity, GameActivity)
│   ├── ps2xRuntime/                  # Lightweight recompiled engine (PS2X_HW_EMU=0, EeSchedulerGame, Android HUD)
│   ├── ps2xIOP/                      # Minimal host IOP layer (ps2_iop_game)
│   └── thirdparty/libmpeg2/          # Native MPEG-2 decoder for .PSS FMVs
├── War_of_the_Monsters_recomp/       # War of the Monsters native layer (renderer, 989snd audio, PAL, saves, mods)
│   ├── native/                       # OpenGL ES renderer, NEON dustTexture, FMV, PAL decompressor, VtxStream
│   └── tools/                        # User ELF extraction & VU0 recompilation utilities
└── docs/                             # Cover art and real Android screenshots
```

---

## Build from Source

### Requirements
- **Android NDK `28.2.13676358`** and **Android SDK 34** (CMake `3.22.1`, Ninja).
- **JDK 17** and **Gradle 8.9+**.
- Your own legal `SCUS_971.97` ELF (NTSC-U, SHA-1 in `War_of_the_Monsters_recomp/SCUS_971.97.sha1`) to generate the recompiled C++ sources locally:
  1. Generate the recompiled code under `War_of_the_Monsters_recomp/recomp/retail/` using `PS2Recomp` with `War_of_the_Monsters_recomp/config/`, and generate `native/wotm_vu0_native.gen.inc` with `War_of_the_Monsters_recomp/tools/vu0native.py`.
  2. Configure `PS2Recomp/android/local.properties` pointing to your `sdk.dir`.
  3. Build the `Release -O3` ARM64 APK:
     ```bash
     cd PS2Recomp/android
     gradle :app:assembleRelease
     ```
  4. Verify alignment and v2 signature with `zipalign` and `apksigner`.

---

## Credits & Acknowledgments

This native Android port builds upon the outstanding work of the PS2 recompilation community:

- [**PS2Recomp**](https://github.com/ran-j/PS2Recomp) by `ran-j` and contributors (static recompiler and base PS2 runtime).
- [**War_of_the_Monsters_recomp**](https://github.com/yanm1103/War_of_the_Monsters_recomp) by `yanm1103` (reverse engineering, native renderer, 989snd audio, and tooling).
- [**raylib**](https://github.com/raysan5/raylib), [**sse2neon**](https://github.com/DLTcollab/sse2neon), and [**libmpeg2**](https://libmpeg2.sourceforge.io/).
- **Android port, Kaiju customizable touch HUD, unified `ULTI` selector, multi-layer PAL support, native FMVs, reversible Unlock All, and ARM64/thermal optimizations:** [@moralesrenzo31-dot](https://github.com/moralesrenzo31-dot).
