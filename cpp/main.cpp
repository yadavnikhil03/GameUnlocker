#include "zygisk.hpp"
#include "context.hpp"
#include "Config.hpp"
#include "RoutingEngine.hpp"
#include "Spoofer.hpp"
#include "HookManager.hpp"
#include "SysPropHook.hpp"
#include "CpuInfoHook.hpp"
#include "Companion.hpp"
#include "logger.hpp"
#include "raii.hpp"
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <thread>

static void connectDaemon() {

    int sock = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sock < 0) return;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    const char* socket_name = "@gameunlocker_daemon";
    addr.sun_path[0] = '\0';
    strncpy(addr.sun_path + 1, socket_name + 1, sizeof(addr.sun_path) - 2);

    int len = offsetof(struct sockaddr_un, sun_path) + strlen(socket_name + 1) + 1;
    if (connect(sock, reinterpret_cast<struct sockaddr*>(&addr), len) == 0) {

        std::string cmd = "CONNECT";
        write(sock, cmd.c_str(), cmd.size());
        char buf[16];
        while (read(sock, buf, sizeof(buf)) > 0) {}
    }
    close(sock);
}
JavaVM* g_vm = nullptr;
extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    return JNI_VERSION_1_6;
}

namespace gameunlocker {

class AppLifecycle : public zygisk::ModuleBase {
public:

    void onLoad(zygisk::Api* api, JNIEnv* env) override {
        api_ = api;
        env_ = env;
    }

    void preServerSpecialize(zygisk::ServerSpecializeArgs* /*args*/) override {
        if (api_) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
        }
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs* args) override {
        if (!api_ || !env_ || !args) return;
        if (args->is_child_zygote && *args->is_child_zygote == JNI_TRUE) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }
        const int appId = (args->uid >= 0) ? (args->uid % 100000) : -1;
        if (appId < 10000 || appId >= 90000) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }
        JniString pkg(env_, args->nice_name);
        const char* package_name = pkg.get();
        if (!package_name) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        std::string pkgStr = package_name;
        auto pos = pkgStr.find(':');
        if (pos != std::string::npos) {
            pkgStr = pkgStr.substr(0, pos);
        }
        if (RoutingEngine::isSystemPackage(pkgStr)) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }
        Context ctx(api_, env_);
        if (!ConfigManager::globalInit(ctx)) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }
        if (ConfigManager::isAppBlacklisted(pkgStr)) {
            LOGI("AppLifecycle: blacklisted app '%s' — skipping", pkgStr.c_str());
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        std::optional<DeviceProfile> profileOpt  = ConfigManager::getProfileForApp(pkgStr);

        bool                         cpuSpoofApp = ConfigManager::isCpuSpoofApp(pkgStr);
        if (!profileOpt.has_value() && !cpuSpoofApp) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }
        LOGI("AppLifecycle: target '%s' [profile=%s cpu_spoof=%d]",
             pkgStr.c_str(),
             profileOpt.has_value() ? profileOpt.value().model.c_str() : "none",
             cpuSpoofApp ? 1 : 0);
        isTargetApp_ = true;
        CompanionManager companion(ctx);
        if (args->uid >= 0) {
            uid_t targetUid = static_cast<uid_t>(args->uid);
            if (companion.whitelistDaemon(targetUid)) {
                LOGI("AppLifecycle: Whitelisted app uid %u for performance daemon",
                     static_cast<unsigned>(targetUid));
            }
        }
        if (cpuSpoofApp) {
            std::string hardware = "Qualcomm Technologies, Inc SM8650";
            if (profileOpt.has_value()) {
                if (!profileOpt.value().hardware.empty() && profileOpt.value().hardware != "qcom") {
                    hardware = profileOpt.value().hardware;
                } else if (!profileOpt.value().soc_model.empty()) {
                    hardware = "Qualcomm Technologies, Inc " + profileOpt.value().soc_model;
                }
            }
            CpuInfoHook::setConfig(true, hardware);
        } else {
            CpuInfoHook::setConfig(false, "");
        }
        SysPropHook::setProfile(profileOpt, cpuSpoofApp && !profileOpt.has_value());
        HookManager hookManager(ctx);
        hookManager.initialize();
        hookManager.enableHooks();
        if (!hookManager.hasActiveHooks()) {
            LOGW("AppLifecycle: no active hooks for '%s' — unloading", pkgStr.c_str());
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            isTargetApp_ = false;
            return;
        }
        if (profileOpt.has_value()) {
            Spoofer spoofer(ctx);
            spoofer.applyDeviceSpoof(profileOpt.value());
        }
        LOGI("AppLifecycle: hooks active for '%s' — module stays loaded", pkgStr.c_str());
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs* /*args*/) override {
        if (isTargetApp_) {

            std::thread(connectDaemon).detach();
        }
    }
private:
    zygisk::Api* api_        = nullptr;
    JNIEnv*      env_        = nullptr;

    bool         isTargetApp_ = false;
};
} 
REGISTER_ZYGISK_MODULE(gameunlocker::AppLifecycle)
REGISTER_ZYGISK_COMPANION(gameunlocker::companionHandler)