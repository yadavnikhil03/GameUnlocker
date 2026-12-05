<div align="center">
  <img src="banner.png" alt="GameUnlocker Banner" width="800">

  **Zygisk module for per-app device, GPU, and CPU spoofing** <br>
  *Native ByteHook PLT/JNI spoofing with a reversible performance daemon and WebUI.*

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
- **GLES & Vulkan Spoofing:** Hooks Java `GLES20`/`GLES30`/`GLES31`/`GLES32.glGetString`, native `glGetString`, `eglGetProcAddress`, `vkGetPhysicalDeviceProperties*`, `vkGetInstanceProcAddr`, and `vkGetDeviceProcAddr`.
- **Isolated `/proc/cpuinfo` Spoofing:** Replaces the `Hardware` label for target processes while preserving the device's real CPU topology and features; uses an in-memory `memfd` without global bind mounts.
- **Reversible Daemon IPC (`gu_controller`):** Applies Qualcomm/Adreno and `schedutil` tuning only while a whitelisted game is connected. A service watchdog restarts it after crashes; boot-scoped baselines are recovered, and a value is restored only if it still matches GameUnlocker's applied value.
- **Dual-Mode WebUI:** Manage profiles, games, CPU-spoof lists, backups, and logs natively via KernelSU / APatch / MMRL WebUI (`ksu.exec`), or Magisk `action.sh` local `httpd` bound to loopback for a five-minute session.

### How It Works

1. **Native IPC Daemon (`gu_controller`):** Started by `common/service.sh` after `sys.boot_completed=1` on abstract socket `@gameunlocker_daemon`. `Companion.cpp` whitelists target game UIDs (`args->uid >= 10000`) via root companion IPC (`SO_PEERCRED`-verified).
2. **Java-Level Spoofing:** During `preAppSpecialize`, `Spoofer.cpp` updates `android.os.Build` (`MANUFACTURER`, `BRAND`, `MODEL`, `DEVICE`, `PRODUCT`, `FINGERPRINT`, `BOARD`, `HARDWARE`, `SOC_MODEL`, `SOC_MANUFACTURER`) and `Build.VERSION.SECURITY_PATCH`.
3. **Native Property, GPU & CPU Hooks:** Using ByteHook (`BYTEHOOK_MODE_AUTOMATIC`), `SysPropHook`, `GpuHook`, and `CpuInfoHook` intercept `__system_property_*`, GL/Vulkan queries, and `/proc/cpuinfo` file opens inside target apps only.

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

#### Prerequisites
- Android NDK `r27c` and CMake `3.22+`
- `jq-linux-arm64` / `jq-linux-armhf` binaries (fetched automatically in CI)

#### Build Native Libraries & Daemon
```bash
cmake -B build/arm64-v8a -S cpp \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-21 -DCMAKE_BUILD_TYPE=Release
cmake --build build/arm64-v8a -j

cmake -B build/armeabi-v7a -S cpp \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=armeabi-v7a -DANDROID_PLATFORM=android-21 -DCMAKE_BUILD_TYPE=Release
cmake --build build/armeabi-v7a -j
```

#### Packaging
See `.github/workflows/build.yml` for the full release ZIP layout. Keep LF line endings on all `.sh` files.

### Credits & License

- [AlirezaParsi/COPG](https://github.com/AlirezaParsi/COPG) — Zygisk spoofing & daemon IPC inspiration
- [topjohnwu/Magisk](https://github.com/topjohnwu/Magisk) — Zygisk API & `libsu`
- [bytedance/bhook](https://github.com/bytedance/bhook) — PLT/GOT hooking (`bytehook`)
- [nlohmann/json](https://github.com/nlohmann/json) — JSON parser

Licensed under the MIT License ([LICENSE](LICENSE)). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
