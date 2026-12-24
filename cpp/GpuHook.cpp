#include "GpuHook.hpp"
#include "logger.hpp"
#include <atomic>
#include <cstring>
#include <dlfcn.h>
#include "NativeHooks.hpp"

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

bool GpuHook::enabled_ = false;

static std::string g_vendor;
static std::string g_renderer;

void GpuHook::setConfig(bool enabled, const std::string& vendor, const std::string& renderer) {
    g_vendor = vendor;
    g_renderer = renderer;
    enabled_ = enabled && (!vendor.empty() || !renderer.empty());
}

static const char* spoofed_gl_vendor() {
    return g_vendor.empty() ? nullptr : g_vendor.c_str();
}

static const char* spoofed_gl_renderer() {
    return g_renderer.empty() ? nullptr : g_renderer.c_str();
}

struct GpuFamily {
    const char* name;
    uint32_t vkVendorId;
};

static const GpuFamily kGpuFamilies[] = {
    {"Adreno", 0x5143},
    {"Mali", 0x13B5},
    {"PowerVR", 0x1010},
    {"Xclipse", 0x144D},
};

// Searches the whole string, since ANGLE wraps the name: "ANGLE (Qualcomm, Adreno (TM) 740, ...)".
static const GpuFamily* findGpuFamily(const char* renderer) {
    if (!renderer) return nullptr;
    for (const auto& family : kGpuFamilies) {
        if (strstr(renderer, family.name)) return &family;
    }
    return nullptr;
}

// Games load shaders and extensions made for the GPU they are told about, and crash when the
// real one is from another family. Only a different model of the same family is safe to report.
static bool canSpoofGpu(const char* realRenderer) {
    const GpuFamily* real = findGpuFamily(realRenderer);
    const bool allowed = real && real == findGpuFamily(spoofed_gl_renderer());
    static std::atomic<bool> warned{false};
    if (!allowed && realRenderer && !warned.exchange(true)) {
        LOGW("GpuHook: keeping the real GPU name, '%s' and '%s' are different families",
             realRenderer, g_renderer.c_str());
    }
    return allowed;
}

static const char* spoofed_gl_string(unsigned int name) {
    if (name == GL_VENDOR) return spoofed_gl_vendor();
    if (name == GL_RENDERER) return spoofed_gl_renderer();
    return nullptr;
}

static jstring (*orig_GLES20_glGetString)(JNIEnv*, jclass, jint) = nullptr;
static jstring (*orig_GLES30_glGetString)(JNIEnv*, jclass, jint) = nullptr;
static jstring (*orig_GLES31_glGetString)(JNIEnv*, jclass, jint) = nullptr;
static jstring (*orig_GLES32_glGetString)(JNIEnv*, jclass, jint) = nullptr;

static jstring handleJniGlGetString(JNIEnv* env, jclass clazz, jint name,
                                    jstring (*orig)(JNIEnv*, jclass, jint)) {
    if (!orig) return nullptr;
    const char* spoofed = spoofed_gl_string(static_cast<unsigned int>(name));
    if (!spoofed) return orig(env, clazz, name);

    jstring renderer = orig(env, clazz, GL_RENDERER);
    if (!renderer) return orig(env, clazz, name);
    const char* chars = env->GetStringUTFChars(renderer, nullptr);
    const bool allowed = canSpoofGpu(chars);
    if (chars) env->ReleaseStringUTFChars(renderer, chars);
    env->DeleteLocalRef(renderer);
    return allowed ? env->NewStringUTF(spoofed) : orig(env, clazz, name);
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
    auto fn = g_direct_glGetString.load(std::memory_order_acquire);
    if (!fn) return nullptr;
    const char* spoofed = spoofed_gl_string(name);
    if (spoofed && canSpoofGpu(reinterpret_cast<const char*>(fn(GL_RENDERER)))) {
        return reinterpret_cast<const unsigned char*>(spoofed);
    }
    return fn(name);
}

static const unsigned char* my_native_glGetString(unsigned int name) {
    BYTEHOOK_STACK_SCOPE();
    const char* spoofed = spoofed_gl_string(name);
    if (spoofed) {
        const unsigned char* renderer = BYTEHOOK_CALL_PREV(my_native_glGetString, GL_RENDERER);
        if (canSpoofGpu(reinterpret_cast<const char*>(renderer))) {
            return reinterpret_cast<const unsigned char*>(spoofed);
        }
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
    const char* renderer = spoofed_gl_renderer();
    const GpuFamily* family = findGpuFamily(renderer);
    if (!family || pProperties->vendorID != family->vkVendorId) return;
    strncpy(pProperties->deviceName, renderer, VK_MAX_PHYSICAL_DEVICE_NAME_SIZE - 1);
    pProperties->deviceName[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE - 1] = '\0';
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

// Android's own renderer picks driver workarounds by GPU name, so it must keep seeing the real one.
static bool isAppLibrary(const char* path, void*) {
    return path && strncmp(path, "/data/", 6) == 0;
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
    const int ret = initNativeHooks();
    if (ret != 0) {
        LOGE("GpuHook: ByteHook init failed (%d)", ret);
        return anyJniHooked;
    }
    const struct {
        const char* symbol;
        void* proxy;
        bytehook_hooked_t onHooked;
    } hooks[] = {
        {"glGetString", reinterpret_cast<void*>(my_native_glGetString), on_native_gl_hooked},
        {"eglGetProcAddress", reinterpret_cast<void*>(my_eglGetProcAddress), nullptr},
        {"vkGetPhysicalDeviceProperties", reinterpret_cast<void*>(my_vkGetPhysicalDeviceProperties),
         on_native_vk_hooked},
        {"vkGetPhysicalDeviceProperties2", reinterpret_cast<void*>(my_vkGetPhysicalDeviceProperties2),
         on_native_vk_hooked},
        {"vkGetPhysicalDeviceProperties2KHR", reinterpret_cast<void*>(my_vkGetPhysicalDeviceProperties2),
         on_native_vk_hooked},
        {"vkGetInstanceProcAddr", reinterpret_cast<void*>(my_vkGetInstanceProcAddr), nullptr},
        {"vkGetDeviceProcAddr", reinterpret_cast<void*>(my_vkGetDeviceProcAddr), nullptr},
    };
    for (const auto& hook : hooks) {
        bytehook_hook_partial(isAppLibrary, nullptr, nullptr, hook.symbol, hook.proxy, hook.onHooked, nullptr);
    }
    LOGI("GpuHook: vendor='%s' renderer='%s' (JNI hooked=%d, native hooks requested)",
         spoofed_gl_vendor() ? spoofed_gl_vendor() : "(none)",
         spoofed_gl_renderer() ? spoofed_gl_renderer() : "(none)",
         anyJniHooked ? 1 : 0);
    return true;
}
REGISTER_HOOK(GpuHook);
}
