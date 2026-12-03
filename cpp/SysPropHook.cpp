#include "SysPropHook.hpp"
#include "HookRegistry.hpp"
#include "logger.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <string_view>
#include <sys/system_properties.h>
#include <unordered_map>
#include <dlfcn.h>
#include <bytehook.h>

#ifndef PROP_NAME_MAX
#define PROP_NAME_MAX 32
#endif

namespace gameunlocker {

std::optional<DeviceProfile> SysPropHook::activeProfile_ = std::nullopt;

bool SysPropHook::cpuSpoofOnly_ = false;

void SysPropHook::setProfile(const std::optional<DeviceProfile>& profile, bool cpuSpoofOnly) {
    activeProfile_ = profile;
    cpuSpoofOnly_ = cpuSpoofOnly;
}

std::optional<DeviceProfile> SysPropHook::getProfile() {
    return activeProfile_;
}

bool SysPropHook::isCpuSpoofOnly() {
    return cpuSpoofOnly_;
}

static inline bool starts_with(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

static inline bool ends_with(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

static bool getSpoofedValue(const char* name, std::string& outValue) {
    if (!name) return false;

    std::string_view prop(name);
    auto profileOpt = SysPropHook::getProfile();
    const bool hasProfile = profileOpt.has_value();
    const bool cpuOnly    = SysPropHook::isCpuSpoofOnly();
    if (!hasProfile && !cpuOnly) return false;
    if (prop == "ro.product.board" || prop == "ro.board.platform") {
        outValue = (hasProfile && !profileOpt->board.empty())
                   ? profileOpt->board : "pineapple";
        return true;
    }
    if (prop == "ro.hardware") {
        outValue = (hasProfile && !profileOpt->hardware.empty())
                   ? profileOpt->hardware : "qcom";
        return true;
    }
    if (prop == "ro.soc.model") {
        outValue = (hasProfile && !profileOpt->soc_model.empty())
                   ? profileOpt->soc_model : "SM8650";
        return true;
    }
    if (prop == "ro.soc.manufacturer") {
        outValue = (hasProfile && !profileOpt->soc_manufacturer.empty())
                   ? profileOpt->soc_manufacturer : "Qualcomm";
        return true;
    }
    if (prop == "ro.vendor.qti.soc_id") {
        if (hasProfile && !profileOpt->soc_id.empty()) {
            outValue = profileOpt->soc_id; return true;
        }
        if (cpuOnly) { outValue = "519"; return true; }
        return false;
    }
    if (prop == "ro.vendor.qti.soc_name") {
        if (hasProfile && !profileOpt->soc_model.empty()) {
            outValue = profileOpt->soc_model; return true;
        }
        if (cpuOnly) { outValue = "SM8650"; return true; }
        return false;
    }
    if (!hasProfile) return false;
    const DeviceProfile& p = profileOpt.value();
    if ((starts_with(prop, "ro.product.") || starts_with(prop, "ro.vendor.product.")) &&
        ends_with(prop, ".manufacturer")) {
        if (!p.manufacturer.empty()) { outValue = p.manufacturer; return true; }
        return false;
    }
    if ((starts_with(prop, "ro.product.") || starts_with(prop, "ro.vendor.product.")) &&
        ends_with(prop, ".model")) {
        if (!p.model.empty()) { outValue = p.model; return true; }
        return false;
    }
    if (starts_with(prop, "ro.product.") && ends_with(prop, ".marketname")) {
        if (!p.model.empty()) { outValue = p.model; return true; }
        return false;
    }
    if ((starts_with(prop, "ro.product.") || starts_with(prop, "ro.vendor.product.")) &&
        ends_with(prop, ".brand")) {
        if (!p.brand.empty()) { outValue = p.brand; return true; }
        return false;
    }
    if (starts_with(prop, "ro.product.") && ends_with(prop, ".brand_for_device")) {
        if (p.brand_for_device.has_value() && !p.brand_for_device->empty()) {
            outValue = p.brand_for_device.value(); return true;
        }
        return false;
    }
    if ((starts_with(prop, "ro.product.") || starts_with(prop, "ro.vendor.product.")) &&
        ends_with(prop, ".device")) {
        if (!p.device.empty()) { outValue = p.device; return true; }
        return false;
    }
    if ((starts_with(prop, "ro.product.") || starts_with(prop, "ro.vendor.product.")) &&
        ends_with(prop, ".name")) {
        if (!p.product.empty()) { outValue = p.product; return true; }
        return false;
    }
    if (prop == "ro.build.product") {
        if (!p.device.empty()) { outValue = p.device; return true; }
        if (!p.product.empty()) { outValue = p.product; return true; }
        return false;
    }
    if (ends_with(prop, ".fingerprint") || prop == "ro.build.fingerprint") {
        if (!p.fingerprint.empty()) { outValue = p.fingerprint; return true; }
        return false;
    }
    if (ends_with(prop, ".security_patch")) {
        if (!p.security_patch.empty()) {
            outValue = p.security_patch; return true;
        }
        return false;
    }
    if (prop == "ro.build.version.release" || prop == "ro.build.version.release_or_codename" ||
        ends_with(prop, ".build.version.release")) {
        if (!p.android_version.empty()) { outValue = p.android_version; return true; }
        if (!p.fingerprint.empty()) {
            size_t c1 = p.fingerprint.find(':');
            if (c1 != std::string::npos) {
                size_t s = p.fingerprint.find('/', c1 + 1);
                if (s != std::string::npos && s > c1 + 1) {
                    outValue = p.fingerprint.substr(c1 + 1, s - c1 - 1);
                    return true;
                }
            }
        }
        return false;
    }
    if ((prop == "ro.build.version.incremental" || ends_with(prop, ".build.version.incremental")) &&
        !p.fingerprint.empty()) {
        int slashes = 0;
        size_t start = 0;
        for (size_t i = 0; i < p.fingerprint.size(); i++) {
            if (p.fingerprint[i] == '/') {
                slashes++;
                if (slashes == 4) { start = i + 1; break; }
            }
        }
        if (start > 0 && start < p.fingerprint.size()) {
            size_t colon2 = p.fingerprint.find(':', start);
            if (colon2 != std::string::npos && colon2 > start) {
                outValue = p.fingerprint.substr(start, colon2 - start);
                return true;
            }
        }
        return false;
    }
    if ((ends_with(prop, ".build.id") || prop == "ro.build.id" ||
         prop == "ro.build.display.id") && !p.fingerprint.empty()) {
        const std::string& fp = p.fingerprint;

        int slashes = 0;
        size_t start = 0;
        for (size_t i = 0; i < fp.size(); i++) {
            if (fp[i] == '/') {
                slashes++;
                if (slashes == 3) start = i + 1;
                if (slashes == 4) {
                    outValue = fp.substr(start, i - start);
                    return !outValue.empty();
                }
            }
        }
        return false;
    }
    if (!p.fingerprint.empty() && (prop == "ro.build.type" || ends_with(prop, ".build.type"))) {
        outValue = "user"; return true;
    }
    if (!p.fingerprint.empty() && (prop == "ro.build.tags" || ends_with(prop, ".build.tags"))) {
        outValue = "release-keys"; return true;
    }
    return false;
}
typedef void (*T_Callback)(void*, const char*, const char*, uint32_t);
typedef void (*prop_read_cb_fn_t)(const prop_info*, T_Callback, void*);
typedef int (*prop_get_fn_t)(const char*, char*);
typedef int (*prop_read_fn_t)(const prop_info*, char*, char*);
typedef const prop_info* (*prop_find_fn_t)(const char*);
typedef uint32_t (*prop_serial_fn_t)(const prop_info*);

struct FakePropEntry {
    std::string name;
    std::string value;
};

static std::mutex g_fake_prop_mutex;
static std::unordered_map<std::string, const prop_info*> g_fake_by_name;
static std::unordered_map<const prop_info*, std::unique_ptr<FakePropEntry>> g_fake_entries;

static const FakePropEntry* findFakeProp(const prop_info* pi) {
    if (!pi) return nullptr;
    std::lock_guard<std::mutex> lock(g_fake_prop_mutex);
    auto it = g_fake_entries.find(pi);
    return (it != g_fake_entries.end()) ? it->second.get() : nullptr;
}

static const prop_info* getOrCreateFakeProp(const char* name, const std::string& val) {
    std::lock_guard<std::mutex> lock(g_fake_prop_mutex);
    auto it = g_fake_by_name.find(name);
    if (it != g_fake_by_name.end()) return it->second;
    auto entry = std::make_unique<FakePropEntry>();
    entry->name = name;
    entry->value = val;
    const prop_info* handle = reinterpret_cast<const prop_info*>(entry.get());
    g_fake_by_name[name] = handle;
    g_fake_entries[handle] = std::move(entry);
    return handle;
}

static std::atomic<prop_read_cb_fn_t> g_direct_prop_read_cb{nullptr};
static std::atomic<prop_get_fn_t> g_direct_prop_get{nullptr};
static std::atomic<prop_read_fn_t> g_direct_prop_read{nullptr};
static std::atomic<prop_find_fn_t> g_direct_prop_find{nullptr};
static std::atomic<prop_serial_fn_t> g_direct_prop_serial{nullptr};

struct PropCallContext {
    T_Callback  realCallback;
    void*       realCookie;
};

static void my_modify_callback(void* cookie, const char* name, const char* value,
                                uint32_t serial) {
    if (!cookie || !name || !value) return;
    auto* ctx = static_cast<PropCallContext*>(cookie);
    if (!ctx->realCallback) return;
    const char* finalValue = value;

    std::string spoofedVal;
    if (getSpoofedValue(name, spoofedVal)) {
        LOGD("SysPropHook: [%s]: '%s' -> '%s'", name, value, spoofedVal.c_str());
        finalValue = spoofedVal.c_str();
    }
    ctx->realCallback(ctx->realCookie, name, finalValue, serial);
}

static void my_system_property_read_callback(const prop_info* pi, T_Callback callback,
                                              void* cookie) {
    BYTEHOOK_STACK_SCOPE();
    if (const FakePropEntry* fake = findFakeProp(pi)) {
        if (callback) callback(cookie, fake->name.c_str(), fake->value.c_str(), 1);
        return;
    }
    if (pi && callback) {
        PropCallContext ctx{ callback, cookie };
        BYTEHOOK_CALL_PREV(my_system_property_read_callback, pi, my_modify_callback, &ctx);
    } else {
        BYTEHOOK_CALL_PREV(my_system_property_read_callback, pi, callback, cookie);
    }
}

static void my_direct_system_property_read_callback(const prop_info* pi, T_Callback callback,
                                                     void* cookie) {
    if (const FakePropEntry* fake = findFakeProp(pi)) {
        if (callback) callback(cookie, fake->name.c_str(), fake->value.c_str(), 1);
        return;
    }
    auto fn = g_direct_prop_read_cb.load(std::memory_order_acquire);
    if (!fn) return;
    if (pi && callback) {
        PropCallContext ctx{ callback, cookie };
        fn(pi, my_modify_callback, &ctx);
    } else {
        fn(pi, callback, cookie);
    }
}

static int copyPropValue(char* dst, const std::string& val) {
    const size_t maxLen = PROP_VALUE_MAX - 1;
    const size_t copyLen = std::min(val.length(), maxLen);
    if (dst) {
        memcpy(dst, val.data(), copyLen);
        dst[copyLen] = '\0';
    }
    return static_cast<int>(copyLen);
}

static int readFakePropEntry(const FakePropEntry* fake, char* name, char* value) {
    if (name) {
        size_t nLen = std::min(fake->name.size(), static_cast<size_t>(PROP_NAME_MAX - 1));
        memcpy(name, fake->name.data(), nLen);
        name[nLen] = '\0';
    }
    return copyPropValue(value, fake->value);
}

static int rewriteSpoofedPropRead(int ret, const char* name, char* value) {
    if (ret >= 0 && name && value) {
        std::string spoofedVal;
        if (getSpoofedValue(name, spoofedVal)) {
            LOGD("SysPropHook: __system_property_read [%s]: -> '%s'", name, spoofedVal.c_str());
            return copyPropValue(value, spoofedVal);
        }
    }
    return ret;
}

static int my_system_property_get(const char* name, char* value) {
    BYTEHOOK_STACK_SCOPE();
    if (!name || !value) {
        return BYTEHOOK_CALL_PREV(my_system_property_get, name, value);
    }

    std::string spoofedVal;
    if (getSpoofedValue(name, spoofedVal)) {
        LOGD("SysPropHook: __system_property_get [%s]: -> '%s'", name, spoofedVal.c_str());
        return copyPropValue(value, spoofedVal);
    }
    return BYTEHOOK_CALL_PREV(my_system_property_get, name, value);
}

static int my_direct_system_property_get(const char* name, char* value) {
    if (name && value) {
        std::string spoofedVal;
        if (getSpoofedValue(name, spoofedVal)) {
            return copyPropValue(value, spoofedVal);
        }
    }
    auto fn = g_direct_prop_get.load(std::memory_order_acquire);
    return fn ? fn(name, value) : 0;
}

static int my_system_property_read(const prop_info* pi, char* name, char* value) {
    BYTEHOOK_STACK_SCOPE();
    if (const FakePropEntry* fake = findFakeProp(pi)) {
        return readFakePropEntry(fake, name, value);
    }
    int ret = BYTEHOOK_CALL_PREV(my_system_property_read, pi, name, value);
    return rewriteSpoofedPropRead(ret, name, value);
}

static int my_direct_system_property_read(const prop_info* pi, char* name, char* value) {
    if (const FakePropEntry* fake = findFakeProp(pi)) {
        return readFakePropEntry(fake, name, value);
    }
    auto fn = g_direct_prop_read.load(std::memory_order_acquire);
    int ret = fn ? fn(pi, name, value) : -1;
    return rewriteSpoofedPropRead(ret, name, value);
}

static const prop_info* my_system_property_find(const char* name) {
    BYTEHOOK_STACK_SCOPE();
    const prop_info* pi = BYTEHOOK_CALL_PREV(my_system_property_find, name);
    if (!pi && name) {
        std::string spoofedVal;
        if (getSpoofedValue(name, spoofedVal)) {
            return getOrCreateFakeProp(name, spoofedVal);
        }
    }
    return pi;
}

static const prop_info* my_direct_system_property_find(const char* name) {
    auto fn = g_direct_prop_find.load(std::memory_order_acquire);
    const prop_info* pi = fn ? fn(name) : nullptr;
    if (!pi && name) {
        std::string spoofedVal;
        if (getSpoofedValue(name, spoofedVal)) {
            return getOrCreateFakeProp(name, spoofedVal);
        }
    }
    return pi;
}

static uint32_t my_system_property_serial(const prop_info* pi) {
    BYTEHOOK_STACK_SCOPE();
    if (findFakeProp(pi)) return 1;
    return BYTEHOOK_CALL_PREV(my_system_property_serial, pi);
}

static uint32_t my_direct_system_property_serial(const prop_info* pi) {
    if (findFakeProp(pi)) return 1;
    auto fn = g_direct_prop_serial.load(std::memory_order_acquire);
    return fn ? fn(pi) : 0;
}

static void* my_dlsym(void* handle, const char* symbol) {
    BYTEHOOK_STACK_SCOPE();
    void* orig = BYTEHOOK_CALL_PREV(my_dlsym, handle, symbol);
    if (!orig || !symbol) return orig;
    if (strcmp(symbol, "__system_property_get") == 0) {
        g_direct_prop_get.store(reinterpret_cast<prop_get_fn_t>(orig), std::memory_order_release);
        return reinterpret_cast<void*>(my_direct_system_property_get);
    }
    if (strcmp(symbol, "__system_property_read_callback") == 0) {
        g_direct_prop_read_cb.store(reinterpret_cast<prop_read_cb_fn_t>(orig), std::memory_order_release);
        return reinterpret_cast<void*>(my_direct_system_property_read_callback);
    }
    if (strcmp(symbol, "__system_property_read") == 0) {
        g_direct_prop_read.store(reinterpret_cast<prop_read_fn_t>(orig), std::memory_order_release);
        return reinterpret_cast<void*>(my_direct_system_property_read);
    }
    if (strcmp(symbol, "__system_property_find") == 0) {
        g_direct_prop_find.store(reinterpret_cast<prop_find_fn_t>(orig), std::memory_order_release);
        return reinterpret_cast<void*>(my_direct_system_property_find);
    }
    if (strcmp(symbol, "__system_property_serial") == 0) {
        g_direct_prop_serial.store(reinterpret_cast<prop_serial_fn_t>(orig), std::memory_order_release);
        return reinterpret_cast<void*>(my_direct_system_property_serial);
    }
    return orig;
}

static void on_hook_status(bytehook_stub_t , int status_code,
                           const char* caller_path, const char* sym_name,
                           void* , void* prev_func, void* ) {
    if (status_code == BYTEHOOK_STATUS_CODE_OK) {
        LOGI("SysPropHook: hook OK for %s in '%s' (prev=%p)",
             sym_name, caller_path ? caller_path : "?", prev_func);
    } else if (status_code != BYTEHOOK_STATUS_CODE_NOSYM &&
               status_code != BYTEHOOK_STATUS_CODE_IGNORE) {
        LOGW("SysPropHook: hook FAILED for %s in '%s' (status=%d)",
             sym_name, caller_path ? caller_path : "?", status_code);
    }
}

bool SysPropHook::onEnable(const Context& ) {

    int ret = bytehook_init(BYTEHOOK_MODE_AUTOMATIC, false);
    if (ret != 0) {
        LOGE("SysPropHook: bytehook_init failed (%d)", ret);
        return false;
    }
    bytehook_hook_all(
        nullptr,                   
        "__system_property_read_callback",
        reinterpret_cast<void*>(my_system_property_read_callback),
        on_hook_status,
        nullptr
    );
    bytehook_hook_all(
        nullptr,
        "__system_property_get",
        reinterpret_cast<void*>(my_system_property_get),
        on_hook_status,
        nullptr
    );
    bytehook_hook_all(
        nullptr,
        "__system_property_read",
        reinterpret_cast<void*>(my_system_property_read),
        on_hook_status,
        nullptr
    );
    bytehook_hook_all(
        nullptr,
        "__system_property_find",
        reinterpret_cast<void*>(my_system_property_find),
        on_hook_status,
        nullptr
    );
    bytehook_hook_all(
        nullptr,
        "__system_property_serial",
        reinterpret_cast<void*>(my_system_property_serial),
        on_hook_status,
        nullptr
    );
    bytehook_hook_all(
        nullptr,
        "dlsym",
        reinterpret_cast<void*>(my_dlsym),
        nullptr,
        nullptr
    );
    LOGI("SysPropHook: active (model='%s', cpu_only=%d)",
         SysPropHook::getProfile().has_value()
             ? SysPropHook::getProfile()->model.c_str() : "none",
         SysPropHook::isCpuSpoofOnly() ? 1 : 0);
    return true;
}
REGISTER_HOOK(SysPropHook);
} 