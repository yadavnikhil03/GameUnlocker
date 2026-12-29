# Changelog

## v2.3.0-beta.5 (Beta 5)

### New
- **Report a problem.** This button in Settings opens the bug report form on GitHub with your log already filled in. You see everything before you post it.

### Fixed
- Games no longer see a different Android version than your phone has. The version did not fit the rest of the system, which can crash games on phones that are not on Android 16.
- The maker of the Samsung phones and of Snapdragon chips is now written the way real phones write it.
- The Games log has only Game Unlocker's own lines. It could include your list of installed modules when you opened KernelSU.
- The message that says where a file was saved fits on the screen.

### Changed
- The saved log has everything a bug report needs: your phone, root manager, Zygisk, memory, and the setup of your installed games.
- The Crashes tab shows why Android closed a game, for example because the phone ran out of memory (Android 11+).
- Performance mode logs each change once. On phones that keep resetting the speed limits, it filled the log every few seconds.
- New phones no longer have an Android version field, since it is not used anymore.

## v2.3.0-beta.4 (Beta 4)

### New
- **Resolution per game.** Let a game draw at 85%, 70% or 50% of your screen's resolution. This is the biggest help for phones with a weak graphics chip. It uses Android's own game service, so nothing is added to the game. Needs Android 12 or newer, and some games or phones may not allow it.
- Works on Android 8 to 11 and on x86_64 emulators.
- 23 more games are set up from the start, including Wuthering Waves, Zenless Zone Zero, Delta Force, Arena Breakout and Arena of Valor.

### Performance mode
- Now works on MediaTek, Exynos, Tensor and Unisoc phones and on newer Adreno chips, not only on older Adreno ones.
- Also speeds up the CPU on plain `schedutil` kernels and on older phones with the `interactive` governor.
- Raises the lowest speed instead of locking the highest one, so the phone can still cool down.
- Puts its values back when a vendor service resets them in the middle of a game.

### Fixed
- With Magisk's built-in Zygisk, the Graphics name switch could crash a game at launch.
- The Graphics name and Processor name switches did nothing for most games under NeoZygisk.
- The Processor name was not changed for every way a game can read it.
- Magisk 24 and 25 did not load the module.
- Games that rename their process, such as Call of Duty: Mobile, could keep seeing your real phone.
- A game could read the module's log lines in its own log.
- The Snapdragon 8 Gen 3 chip ID and the Pixel 9 Pro graphics name were wrong.
- Updates brought back games and switches you had removed. Your changes are now kept. Updating from Beta 3 still brings removed games back one last time, because that version did not save what it needs to tell.
- With an outdated Android System WebView the WebUI kept loading forever. It now tells you to update it.

### Changed
- Starting other apps takes less work.

## v2.3.0-beta.3 (Beta 3)

### Fixed
- Native hooks did nothing on Android 14 QPR2 and newer because ByteHook could not initialize there. They also failed on devices with 16 KB pages.
- Vulkan and EGL could fail to load in spoofed games, because the board and hardware properties they use to find the GPU driver were spoofed too.
- Choosing a new profile for a game that was already in the list reported success but kept the old profile.
- Games with GPU or CPU spoofing could crash at launch, because ByteHook and the Zygisk loader changed the same memory pages.
- GPU spoofing told games they had an Adreno chip on phones with a Mali, PowerVR, or Xclipse GPU, which can crash them when graphics settings change. The GPU name is now only changed to another model of the same family, and Android's own libraries always see the real one.
- Performance mode set `swappiness` to 5, which could get large games killed when memory ran low. Memory settings are no longer changed.
- Updating the module could skip merging new default profiles into your config.
- Getting shared profiles reset the profile you had chosen for each game, and failed on phones without `curl` or `wget`.
- Performance mode stayed on while the game was in the background. It now follows the foreground app.
- A performance value adjusted by the kernel driver was not restored after the game closed.

### Changed
- Device properties are now changed in the game's own memory and the module unloads before the game starts. Nothing stays loaded unless GPU or CPU spoofing is on for that game.
- **GPU spoofing is off by default.** Turn it on per game with the Graphics name switch. It stays in the game's memory, so anti-cheat can detect it, and a GPU that differs from yours can cause graphics problems.
- New WebUI with three pages: Games, Phones, and Settings. Tap a game, swipe to the phone it should see, and turn GPU or CPU spoofing on or off, without typing package names. Games you haven't installed are folded away.
- Games no longer connect to the performance daemon. The root side follows the game process instead.
- The log now has a Crashes tab, and saved logs include recent crashes of your games.
- Updated ByteHook to 1.0.10 and jq to 1.8.2.

## v2.3.0-beta.2 (Beta 2)

### Stability
- Check the controller's abstract socket before starting it, avoiding repeated launch attempts when the daemon is already listening.

### WebUI
- Add a theme button that follows the device theme by default and remembers manual light or dark selections.
- Refine the responsive layout, typography, icons, and color contrast across the dashboard and settings.
- Respect reduced-motion preferences and keep narrow-screen layouts within the viewport.

## v2.3.0-beta.1 (Beta 1)

### Android 12–17 Compatibility & Native Stability
- **SDK-level clarification:** Device profiles spoof Android release strings, but do not change the numeric `SDK_INT` or `ro.build.version.sdk`; apps may still observe the real API level.
- **16 KB Page-Size Support:** Built native binaries (`libgameunlocker.so`, `gu_controller`) with 16 KB ELF `PT_LOAD` alignment (`-Wl,-z,max-page-size=16384`) on NDK `r27c` for Android 15–17 devices.
- **ByteHook & JNI Fixes:** Added `BYTEHOOK_STACK_SCOPE()` / `BYTEHOOK_CALL_PREV` chaining in native hooks, fixed `__system_property_read` return checks, and hooked `eglGetProcAddress` / `vkGetInstanceProcAddr` / `vkGetDeviceProcAddr`.
- **Isolated `/proc/cpuinfo` Spoof:** Replaced global `/proc/cpuinfo` bind-mounting with per-process `memfd_create` redirection inside `CpuInfoHook`.
- **Bootloop Prevention & Reversible Tuning:** Removed global `system.prop` overrides, enforced `is_child_zygote` / root-manager exclusions, added boot-scoped performance baselines with conditional restore and daemon restart recovery, and removed the standalone APK.

### Security, Profiles & Logging
- **2025–2026 Flagship Profiles & Deeper Spoofing:** Added `SAMSUNG_S25_ULTRA` (`SM8750` / `Adreno (TM) 830`), refreshed built-in profiles (`SAMSUNG_S24_ULTRA`, `PIXEL_9_PRO`, `REDMAGIC_9_PRO`, `XIAOMI_11T_PRO`) + `cloud_profiles.json`, spoofed `Build.VERSION.RELEASE`/`INCREMENTAL` and missing properties, and intercepted `dlsym` property lookups.
- **WebUI Hardening:** Enforced fail-closed token auth and `POST`-only mutations in `api.sh`, escaped dynamic UI content, and stripped URL auth tokens from browser history.
- **Persistent Session Logging:** Added session/previous-boot logging (`/data/adb/gameunlocker/logs/session.log` & `session.prev.log`) across scripts, daemon, and WebUI Logs tab.

## v2.2.0-rc1 (Pre-Release)

### Major Fix
- **Fixed WebUI completely broken in KernelSU/MMRL**: KSUWebUI does not support CGI script execution — all `fetch('cgi-bin/api.sh')` calls were returning raw shell script text instead of JSON. Implemented a **dual-mode API layer** that auto-detects the environment:
  - **KSUWebUI mode**: Uses `ksu.exec()` JavaScript bridge to execute shell commands natively with root privileges
  - **Magisk browser mode**: Falls back to `fetch()` CGI for backward compatibility
  - All 11 API actions (get_config, device_info, add/remove game, profiles, logs, cloud update, backup/restore) are fully mapped

### Security Improvements
- Added authentication token enforcement for WebUI API in browser mode
- Replaced `strcpy` with `strncpy` + null-termination in SysPropHook for buffer safety
- Added config parsing failure logging for easier debugging

### Bug Fixes
- Fixed stale `auth_token` file persisting after module update causing API lockout
- Fixed uninstall cleanup missing `gameunlocker_apps.json` temp file
- Improved error display in WebUI — shows specific error messages instead of silent failures

## v2.1.1

### New Features
- **Magisk Companion App**: The WebUI has been completely overhauled with a modern, high-fidelity Material Design 3 aesthetic. For Magisk users, the module now automatically installs a native Android Companion App (`GameUnlockerUI`) in your launcher. This app utilizes `libsu` for robust, native root shell execution without deadlocks on large outputs. (Resolves #11)

### Bug Fixes
- **Fixed spoofing bypass on Android 14+ native games (Resolves #14)**: Added comprehensive `Build.BOARD` and `Build.HARDWARE` spoofing. Games that check the device board via `__system_property_get` or JNI will now correctly see the profile's SoC platform (e.g., `kalama` / `qcom`) instead of the real device's hardware.
- **Fixed string-valued `Build$VERSION` spoofing missing**: The module spoofs `Build$VERSION.RELEASE` and `Build$VERSION.INCREMENTAL` from the selected profile. Numeric `SDK_INT` remains the real device API level.
- **Fixed `Build.DISPLAY` extraction**: The fingerprint parsing logic now extracts the correct display string instead of "release-keys", reducing the risk of anti-tamper detection.
- **Fixed incorrect Game Package Names**: Removed fake and incorrect package variants. BGMI is confirmed to only use `com.pubg.imobile`. PUBG Mobile Lite is now correctly mapped to `com.tencent.iglite`. Free Fire is correctly mapped to `com.dts.freefireth` and the incorrect entry was removed.
