<div align="center">
  <img src="banner.png" alt="GameUnlocker Banner" width="800">

  **Zygisk module for per-app device, GPU, and CPU spoofing** <br>
  *Per-app device spoofing with a reversible performance daemon and WebUI.*

  [![Version](https://img.shields.io/github/v/tag/yadavnikhil03/GameUnlocker?label=version&color=blue)](https://github.com/yadavnikhil03/GameUnlocker/releases/latest)
  [![Latest Downloads](https://img.shields.io/github/downloads/yadavnikhil03/GameUnlocker/latest/total?style=for-the-badge&color=orange&label=downloads)](https://github.com/yadavnikhil03/GameUnlocker/releases/latest)
  [![License](https://img.shields.io/github/license/yadavnikhil03/GameUnlocker?style=for-the-badge&color=green)](LICENSE)
  [![Android](https://img.shields.io/badge/Android-12.0+-3DDC84?style=for-the-badge&logo=android)](https://www.android.com/)

  <p align="center">
    <a href="#features">Features</a> •
    <a href="#how-it-works">How It Works</a> •
    <a href="#installation">Installation</a> •
    <a href="#configuration">Configuration</a> •
    <a href="#building-from-source">Build</a>
  </p>
</div>

---

> [!IMPORTANT]
> Behavior varies across OEM ROMs and kernels. If a game still caps FPS or fails to hook, [open an issue](https://github.com/yadavnikhil03/GameUnlocker/issues) with `adb logcat -s GameUnlocker` output and your device details.

> [!WARNING]
> Modifying system behavior carries risk of account flags or boot issues. Use at your own risk.

### Overview

GameUnlocker is a Zygisk module for Magisk, KernelSU, and APatch that spoofs device identity (`android.os.Build`, system properties, GLES/Vulkan GPU strings, and per-process `/proc/cpuinfo`) exclusively inside configured game processes so games unlock higher frame-rate and graphics tiers without touching banking apps or system services.

### Features

- **Per-App Routing:** Assign different flagship device profiles per package (`SAMSUNG_S24_ULTRA`, `REDMAGIC_9_PRO`, `PIXEL_9_PRO`, `XIAOMI_11T_PRO`, or custom profiles).
- **Unloads Before the Game Starts:** Device properties are rewritten in private memory pages of the game process, then the library is unloaded. Other apps keep seeing the real values.
- **Optional GLES & Vulkan Spoofing:** Per-game switch, off by default. Covers `glGetString`, `eglGetProcAddress`, and `vkGetPhysicalDeviceProperties*`. The hooks stay in the game's memory, so anti-cheat can detect them.
- **Isolated `/proc/cpuinfo` Spoofing:** Per-app switch that replaces the `Hardware` label and keeps the device's real CPU topology and features. It uses an in-memory `memfd` without bind mounts. Like GPU spoofing, it keeps hooks loaded.
- **Reversible Performance Daemon (`gu_controller`):** Applies Adreno and `schedutil` tuning only while a configured game is in use. Phones without these controls are left as they are. Boot-scoped baselines survive a daemon crash, and a value is restored only if it still matches what GameUnlocker applied.
- **WebUI:** Tap a game and swipe to the phone it should see. Back up your setup, exclude apps, and read logs from the same place. Opens in KernelSU, APatch, MMRL, or KSU WebUI, or in your browser through Magisk's Action button (a loopback server that closes after five minutes).

### How It Works

1. **Performance Daemon (`gu_controller`):** Started by `common/service.sh` after boot. The root companion hands it the uid and pid of each configured game, and the daemon follows that process until it exits. It only accepts connections from root.
2. **Java-Level Spoofing:** During `preAppSpecialize`, `Spoofer.cpp` updates `android.os.Build` (`MANUFACTURER`, `BRAND`, `MODEL`, `DEVICE`, `PRODUCT`, `FINGERPRINT`, `BOARD`, `HARDWARE`, `SOC_MODEL`, `SOC_MANUFACTURER`) and `Build.VERSION.SECURITY_PATCH`.
3. **System Properties:** During `postAppSpecialize`, `PropSpoof.cpp` swaps the property pages that hold matching `ro.*` entries for private copies and edits those. `ro.hardware`, `ro.board.platform`, and `ro.product.board` keep their real values because the graphics driver loaders depend on them.
4. **Optional GPU & CPU Hooks:** `GpuHook` and `CpuInfoHook` use ByteHook (`BYTEHOOK_MODE_AUTOMATIC`) and are installed only for games that have them turned on.

### Requirements

- **Android:** Android 12+ (API 31+)
- **Root Manager:** [Magisk](https://github.com/topjohnwu/Magisk) ≥ 24.0, [KernelSU](https://github.com/tiann/KernelSU), or [APatch](https://github.com/bmax121/APatch)
- **Zygisk:** Standalone [ZygiskNext](https://github.com/Dr-TSNG/ZygiskNext), [ReZygisk](https://github.com/PerformanC/ReZygisk), or [NeoZygisk](https://github.com/JingMatrix/NeoZygisk)
- **ABI:** `arm64-v8a` or `armeabi-v7a`

### Installation

1. Install and enable an active Zygisk provider (ZygiskNext, ReZygisk, or NeoZygisk).
2. Download `GameUnlocker_v*.zip` from [Releases](https://github.com/yadavnikhil03/GameUnlocker/releases/latest).
3. Flash the ZIP in Magisk, KernelSU, or APatch.
4. Reboot.

### Configuration

- **KernelSU / APatch / MMRL:** Open the module's WebUI directly from your manager (or tap **Action**).
- **Magisk:** Tap **Action** in Magisk Manager to launch KSUWebUI (if installed) or the built-in local `httpd` WebUI in your browser.

*Only apps matching an explicit rule in `routing_rules` or `cpu_spoof.with_cpu` are spoofed; unlisted apps and blacklisted banking apps are skipped untouched. Restart target games (or reboot) after editing `config.json`.*

Device profiles spoof Android release strings, but the numeric SDK/API level remains that of the real device.

### Troubleshooting

- **No effect in game:** Verify Zygisk is active and check `adb shell logcat -s GameUnlocker`.
- **Thermal throttling / FPS drops:** Disable conflicting thermal modules or check kernel throttling.
- **Bootloop recovery:** Boot into recovery or Magisk Safe Mode (`adb wait-for-device shell magisk --remove-modules`) and remove `/data/adb/modules/Game-Unlocker`.

### Building from Source

You need Android NDK `r27c`, CMake 3.22 or newer, Ninja, `curl`, and `zip`.

```bash
export ANDROID_NDK=/path/to/android-ndk-r27c
bash .github/scripts/check.sh     # scripts, WebUI, config, and version numbers
bash .github/scripts/package.sh   # both ABIs, ZIP is saved in build/
```

GitHub Actions runs the same two scripts on every push and for every release. Keep LF line endings on all `.sh` files.

### Credits & License

- [AlirezaParsi/COPG](https://github.com/AlirezaParsi/COPG) — Zygisk spoofing & daemon IPC inspiration
- [topjohnwu/Magisk](https://github.com/topjohnwu/Magisk) — Zygisk API & `libsu`
- [bytedance/bhook](https://github.com/bytedance/bhook) — PLT/GOT hooking (`bytehook`)
- [nlohmann/json](https://github.com/nlohmann/json) — JSON parser

Licensed under the MIT License ([LICENSE](LICENSE)). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
