#pragma once
#include "bytehook.h"
#include <cstring>

namespace gameunlocker {

// Zygisk loaders patch the GOT of these libraries themselves and write the
// original pointers back when they unload. ByteHook leaves the pages read-only
// after a hook, which turns that write into a crash, so keep it out of them.
inline int initNativeHooks() {
    const int ret = bytehook_init(BYTEHOOK_MODE_AUTOMATIC, false);
    if (ret != BYTEHOOK_STATUS_CODE_OK) return ret;
    for (const char* library : {"libandroid_runtime.so", "libart.so", "libnativebridge.so"}) {
        const int ignored = bytehook_add_ignore(library);
        if (ignored != BYTEHOOK_STATUS_CODE_OK) return ignored;
    }
    return BYTEHOOK_STATUS_CODE_OK;
}

// True for libraries that came with the app, on the phone or on an SD card set up as internal storage.
// Android's own libraries should keep seeing the real hardware.
inline bool isAppLibrary(const char* path) {
    return path && (strncmp(path, "/data/", 6) == 0 || strncmp(path, "/mnt/expand/", 12) == 0);
}

} // namespace gameunlocker
