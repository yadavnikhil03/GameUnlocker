#include "GpuHook.hpp"
#include "logger.hpp"
#include "SysPropHook.hpp"
#include <atomic>
#include <cstring>
#include <dlfcn.h>
#include <bytehook.h>

#define GL_VENDOR   0x1F00
#define GL_RENDERER 0x1F01
#define VK_MAX_PHYSICAL_DEVICE_NAME_SIZE 256
struct VkPhysicalDeviceProperties {
    uint32_t apiVersion;
    uint32_t driverVersion;
    uint32_t vendorID;
    uint32_t deviceID;
    uint32_t deviceType;
    char deviceName[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
    uint8_t pipelineCacheUUID[16];
};
struct VkPhysicalDeviceProperties2 {
    uint32_t sType;

    void* pNext;
    VkPhysicalDeviceProperties properties;
};

namespace gameunlocker {

static const char* spoofed_gl_vendor() {
    static std::string cached;
    static bool initialized = false;
    if (!initialized) {
        initialized = true;
        auto profileOpt = SysPropHook::getProfile();
        if (profileOpt.has_value() && !profileOpt.value().gl_vendor.empty()) {
            cached = profileOpt.value().gl_vendor;
        }
    }
    return cached.empty() ? nullptr : cached.c_str();
}

static const char* spoofed_gl_renderer() {
    static std::string cached;
    static bool initialized = false;
    if (!initialized) {
        initialized = true;
        auto profileOpt = SysPropHook::getProfile();
        if (profileOpt.has_value() && !profileOpt.value().gl_renderer.empty()) {
            cached = profileOpt.value().gl_renderer;
        }
    }
    return cached.empty() ? nullptr : cached.c_str();
}

static uint32_t spoofed_vk_vendor_id() {
    const char* v = spoofed_gl_vendor();
    if (!v) return 0;
    std::string vendor(v);
    if (vendor.find("Qualcomm") != std::string::npos) return 0x5143;
    if (vendor.find("ARM") != std::string::npos) return 0x13B5;
    if (vendor.find("Imagination") != std::string::npos) return 0x1010;
    return 0x5143;
}

static uint32_t spoofed_vk_device_id() {
    const char* v = spoofed_gl_vendor();
    if (!v) return 0;
    std::string vendor(v);
    if (vendor.find("Qualcomm") != std::string::npos) return 0x07050000;
    if (vendor.find("ARM") != std::string::npos) return 0x7150;
    return 0x0;
}

static jstring (*orig_GLES20_glGetString)(JNIEnv*, jclass, jint) = nullptr;
static jstring (*orig_GLES30_glGetString)(JNIEnv*, jclass, jint) = nullptr;
static jstring (*orig_GLES31_glGetString)(JNIEnv*, jclass, jint) = nullptr;
static jstring (*orig_GLES32_glGetString)(JNIEnv*, jclass, jint) = nullptr;

static jstring handleJniGlGetString(JNIEnv* env, jclass clazz, jint name,
                                    jstring (*orig)(JNIEnv*, jclass, jint)) {
    if (name == GL_VENDOR) {
        if (const char* v = spoofed_gl_vendor()) return env->NewStringUTF(v);
    }
    if (name == GL_RENDERER) {
        if (const char* r = spoofed_gl_renderer()) return env->NewStringUTF(r);
    }
    return orig ? orig(env, clazz, name) : nullptr;
}

static jstring my_GLES20_glGetString(JNIEnv* env, jclass clazz, jint name) {
    return handleJniGlGetString(env, clazz, name, orig_GLES20_glGetString);
}

static jstring my_GLES30_glGetString(JNIEnv* env, jclass clazz, jint name) {
    return handleJniGlGetString(env, clazz, name, orig_GLES30_glGetString);
}

static jstring my_GLES31_glGetString(JNIEnv* env, jclass clazz, jint name) {
    return handleJniGlGetString(env, clazz, name, orig_GLES31_glGetString);
}

static jstring my_GLES32_glGetString(JNIEnv* env, jclass clazz, jint name) {
    return handleJniGlGetString(env, clazz, name, orig_GLES32_glGetString);
}

typedef const unsigned char* (*native_glGetString_t)(unsigned int);
static std::atomic<native_glGetString_t> g_direct_glGetString{nullptr};

static const unsigned char* my_direct_glGetString(unsigned int name) {
    if (name == GL_VENDOR) {
        if (const char* v = spoofed_gl_vendor()) return reinterpret_cast<const unsigned char*>(v);
    }
    if (name == GL_RENDERER) {
        if (const char* r = spoofed_gl_renderer()) return reinterpret_cast<const unsigned char*>(r);
    }
    auto fn = g_direct_glGetString.load(std::memory_order_acquire);
    return fn ? fn(name) : nullptr;
}

static const unsigned char* my_native_glGetString(unsigned int name) {
    BYTEHOOK_STACK_SCOPE();
    if (name == GL_VENDOR) {
        if (const char* v = spoofed_gl_vendor()) return reinterpret_cast<const unsigned char*>(v);
    }
    if (name == GL_RENDERER) {
        if (const char* r = spoofed_gl_renderer()) return reinterpret_cast<const unsigned char*>(r);
    }
    return BYTEHOOK_CALL_PREV(my_native_glGetString, name);
}

static void on_native_gl_hooked(bytehook_stub_t , int status, const char* caller_path,
                                 const char* , void* , void* prev_func, void* ) {
    if (status == BYTEHOOK_STATUS_CODE_OK) {
        LOGI("GpuHook: native glGetString hook OK in '%s' (prev=%p)",
             caller_path ? caller_path : "?", prev_func);
    } else if (status != BYTEHOOK_STATUS_CODE_NOSYM && status != BYTEHOOK_STATUS_CODE_IGNORE) {
        LOGW("GpuHook: native glGetString hook failed in '%s' (status=%d)",
             caller_path ? caller_path : "?", status);
    }
}

typedef void (*native_vkGetPhysicalDeviceProperties_t)(void*, VkPhysicalDeviceProperties*);
typedef void (*native_vkGetPhysicalDeviceProperties2_t)(void*, VkPhysicalDeviceProperties2*);

static std::atomic<native_vkGetPhysicalDeviceProperties_t> g_direct_vkProps{nullptr};
static std::atomic<native_vkGetPhysicalDeviceProperties2_t> g_direct_vkProps2{nullptr};

static void applyVulkanSpoof(VkPhysicalDeviceProperties* pProperties) {
    if (!pProperties) return;
    if (const char* r = spoofed_gl_renderer()) {
        strncpy(pProperties->deviceName, r, VK_MAX_PHYSICAL_DEVICE_NAME_SIZE - 1);
        pProperties->deviceName[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE - 1] = '\0';
    }
    if (uint32_t vid = spoofed_vk_vendor_id()) {
        pProperties->vendorID = vid;
    }
    if (uint32_t did = spoofed_vk_device_id()) {
        pProperties->deviceID = did;
    }
}

static void my_direct_vkGetPhysicalDeviceProperties(void* physicalDevice, VkPhysicalDeviceProperties* pProperties) {
    auto fn = g_direct_vkProps.load(std::memory_order_acquire);
    if (fn) fn(physicalDevice, pProperties);
    applyVulkanSpoof(pProperties);
}

static void my_direct_vkGetPhysicalDeviceProperties2(void* physicalDevice, VkPhysicalDeviceProperties2* pProperties) {
    auto fn = g_direct_vkProps2.load(std::memory_order_acquire);
    if (fn) fn(physicalDevice, pProperties);
    if (pProperties) applyVulkanSpoof(&pProperties->properties);
}

static void my_vkGetPhysicalDeviceProperties(void* physicalDevice, VkPhysicalDeviceProperties* pProperties) {
    BYTEHOOK_STACK_SCOPE();
    BYTEHOOK_CALL_PREV(my_vkGetPhysicalDeviceProperties, physicalDevice, pProperties);
    applyVulkanSpoof(pProperties);
}

static void my_vkGetPhysicalDeviceProperties2(void* physicalDevice, VkPhysicalDeviceProperties2* pProperties) {
    BYTEHOOK_STACK_SCOPE();
    BYTEHOOK_CALL_PREV(my_vkGetPhysicalDeviceProperties2, physicalDevice, pProperties);
    if (pProperties) applyVulkanSpoof(&pProperties->properties);
}

static void on_native_vk_hooked(bytehook_stub_t , int status, const char* caller_path,
                                 const char* sym_name, void* , void* , void* ) {
    if (status == BYTEHOOK_STATUS_CODE_OK) {
        LOGI("GpuHook: native %s hook OK in '%s'", sym_name, caller_path ? caller_path : "?");
    }
}

typedef void (*egl_proc_fn_t)(void);

static egl_proc_fn_t my_eglGetProcAddress(const char* procname) {
    BYTEHOOK_STACK_SCOPE();
    egl_proc_fn_t orig = BYTEHOOK_CALL_PREV(my_eglGetProcAddress, procname);
    if (procname && orig && strcmp(procname, "glGetString") == 0) {
        g_direct_glGetString.store(reinterpret_cast<native_glGetString_t>(orig), std::memory_order_release);
        return reinterpret_cast<egl_proc_fn_t>(my_direct_glGetString);
    }
    return orig;
}

static egl_proc_fn_t resolveVulkanProcHook(const char* pName, egl_proc_fn_t orig) {
    if (!pName || !orig) return orig;
    if (strcmp(pName, "vkGetPhysicalDeviceProperties") == 0) {
        g_direct_vkProps.store(reinterpret_cast<native_vkGetPhysicalDeviceProperties_t>(orig), std::memory_order_release);
        return reinterpret_cast<egl_proc_fn_t>(my_direct_vkGetPhysicalDeviceProperties);
    }
    if (strcmp(pName, "vkGetPhysicalDeviceProperties2") == 0 ||
        strcmp(pName, "vkGetPhysicalDeviceProperties2KHR") == 0) {
        g_direct_vkProps2.store(reinterpret_cast<native_vkGetPhysicalDeviceProperties2_t>(orig), std::memory_order_release);
        return reinterpret_cast<egl_proc_fn_t>(my_direct_vkGetPhysicalDeviceProperties2);
    }
    return orig;
}

static egl_proc_fn_t my_vkGetInstanceProcAddr(void* instance, const char* pName) {
    BYTEHOOK_STACK_SCOPE();
    return resolveVulkanProcHook(pName, BYTEHOOK_CALL_PREV(my_vkGetInstanceProcAddr, instance, pName));
}

static egl_proc_fn_t my_vkGetDeviceProcAddr(void* device, const char* pName) {
    BYTEHOOK_STACK_SCOPE();
    return resolveVulkanProcHook(pName, BYTEHOOK_CALL_PREV(my_vkGetDeviceProcAddr, device, pName));
}

bool GpuHook::onEnable(const Context& ctx) {
    JNIEnv* env = ctx.getEnv();
    zygisk::Api* api = ctx.getApi();
    if (!env || !api) {
        LOGE("GpuHook: JNIEnv or Api is null");
        return false;
    }

    bool anyJniHooked = false;
    struct GlTarget {
        const char* className;
        jstring (*proxy)(JNIEnv*, jclass, jint);
        jstring (**orig)(JNIEnv*, jclass, jint);
    };
    const GlTarget targets[] = {
        {"android/opengl/GLES20", my_GLES20_glGetString, &orig_GLES20_glGetString},
        {"android/opengl/GLES30", my_GLES30_glGetString, &orig_GLES30_glGetString},
        {"android/opengl/GLES31", my_GLES31_glGetString, &orig_GLES31_glGetString},
        {"android/opengl/GLES32", my_GLES32_glGetString, &orig_GLES32_glGetString},
    };
    for (const auto& t : targets) {
        JNINativeMethod method = {"glGetString", "(I)Ljava/lang/String;", reinterpret_cast<void*>(t.proxy)};
        api->hookJniNativeMethods(env, t.className, &method, 1);
        if (method.fnPtr) {
            *t.orig = reinterpret_cast<jstring (*)(JNIEnv*, jclass, jint)>(method.fnPtr);
            anyJniHooked = true;
        }
    }
    bytehook_init(BYTEHOOK_MODE_AUTOMATIC, false);
    bytehook_hook_all(nullptr, "glGetString",
                      reinterpret_cast<void*>(my_native_glGetString),
                      on_native_gl_hooked, nullptr);
    bytehook_hook_all(nullptr, "eglGetProcAddress",
                      reinterpret_cast<void*>(my_eglGetProcAddress),
                      nullptr, nullptr);
    bytehook_hook_all(nullptr, "vkGetPhysicalDeviceProperties",
                      reinterpret_cast<void*>(my_vkGetPhysicalDeviceProperties),
                      on_native_vk_hooked, nullptr);
    bytehook_hook_all(nullptr, "vkGetPhysicalDeviceProperties2",
                      reinterpret_cast<void*>(my_vkGetPhysicalDeviceProperties2),
                      on_native_vk_hooked, nullptr);
    bytehook_hook_all(nullptr, "vkGetPhysicalDeviceProperties2KHR",
                      reinterpret_cast<void*>(my_vkGetPhysicalDeviceProperties2),
                      on_native_vk_hooked, nullptr);
    bytehook_hook_all(nullptr, "vkGetInstanceProcAddr",
                      reinterpret_cast<void*>(my_vkGetInstanceProcAddr),
                      nullptr, nullptr);
    bytehook_hook_all(nullptr, "vkGetDeviceProcAddr",
                      reinterpret_cast<void*>(my_vkGetDeviceProcAddr),
                      nullptr, nullptr);
    LOGI("GpuHook: vendor='%s' renderer='%s' (JNI hooked=%d, native hooks requested)",
         spoofed_gl_vendor() ? spoofed_gl_vendor() : "(none)",
         spoofed_gl_renderer() ? spoofed_gl_renderer() : "(none)",
         anyJniHooked ? 1 : 0);
    return true;
}
REGISTER_HOOK(GpuHook);
}