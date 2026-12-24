#pragma once
#include "bytehook.h"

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

} // namespace gameunlocker
