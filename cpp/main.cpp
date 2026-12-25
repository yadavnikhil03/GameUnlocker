#include "zygisk.hpp"
#include "context.hpp"
#include "Companion.hpp"
#include "Config.hpp"
#include "CpuInfoHook.hpp"
#include "GpuHook.hpp"
#include "HookManager.hpp"
#include "PropSpoof.hpp"
#include "RoutingEngine.hpp"
#include "Spoofer.hpp"
#include "logger.hpp"
#include "raii.hpp"
#include <optional>
#include <string>
#include <string_view>

namespace gameunlocker {

static constexpr int kPerUserRange = 100000;
static constexpr int kFirstAppId = 10000;
static constexpr int kFirstIsolatedId = 90000;

static std::string cpuHardwareName(const DeviceProfile& profile) {
    if (!profile.hardware.empty() && profile.hardware != "qcom") return profile.hardware;
    if (!profile.soc_model.empty()) return "Qualcomm Technologies, Inc " + profile.soc_model;
    return "Qualcomm Technologies, Inc SM8650";
}

class AppLifecycle : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api* api, JNIEnv* env) override {
        api_ = api;
        env_ = env;
    }

    void preServerSpecialize(zygisk::ServerSpecializeArgs* /*args*/) override {
        api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs* args) override {
        // Zygisk unloads the library after postAppSpecialize. Only the optional
        // GPU and cpuinfo hooks have to stay mapped in the game.
        if (!prepare(args)) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
        }
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs* /*args*/) override {
        // Specialization may reload the property areas, so patch them afterwards.
        if (profile_) PropSpoof::apply(*profile_);
        profile_.reset();
    }

private:
    // The data folder is named after the package. A process can have any name.
    static std::string packageName(const char* dataDir, const std::string& process) {
        if (dataDir) {
            const std::string_view path = dataDir;
            const std::string_view folder = path.substr(path.rfind('/') + 1);
            if (folder.find('.') != std::string_view::npos) return std::string(folder);
        }
        return process.substr(0, process.find(':'));
    }

    // Returns true if the library has to stay loaded.
    bool prepare(zygisk::AppSpecializeArgs* args) {
        if (args->is_child_zygote && *args->is_child_zygote) return false;
        const int appId = args->uid % kPerUserRange;
        if (appId < kFirstAppId || appId >= kFirstIsolatedId) return false;

        JniString niceName(env_, args->nice_name);
        if (!niceName.get()) return false;
        const std::string process = niceName.get();
        const bool mainProcess = process.find(':') == std::string::npos;
        const std::string package = packageName(JniString(env_, args->app_data_dir).get(), process);
        if (RoutingEngine::isSystemPackage(package)) return false;

        Context ctx(api_, env_);
        if (!ConfigManager::loadFor(ctx, package) || ConfigManager::isAppBlacklisted(package)) return false;

        profile_ = ConfigManager::getProfileForApp(package);
        const bool cpuSpoof = ConfigManager::isCpuSpoofApp(package);
        const bool gpuSpoof = profile_ && ConfigManager::isGpuSpoofApp(package);
        if (!profile_ && !cpuSpoof) return false;

        if (!profile_) {
            // Keep the SoC properties in line with the spoofed cpuinfo.
            profile_.emplace();
            profile_->soc_model = "SM8650";
            profile_->soc_manufacturer = "Qualcomm";
            profile_->soc_id = "557";
        }
        LOGI("%s: model=%s cpu=%d gpu=%d", process.c_str(),
             profile_->model.empty() ? "(unchanged)" : profile_->model.c_str(), cpuSpoof, gpuSpoof);

        if (mainProcess) CompanionManager(ctx).startSession(args->uid);
        Spoofer(ctx).applyDeviceSpoof(*profile_);
        if (!cpuSpoof && !gpuSpoof) return false;

        CpuInfoHook::setConfig(cpuSpoof, cpuHardwareName(*profile_));
        GpuHook::setConfig(gpuSpoof, profile_->gl_vendor, profile_->gl_renderer);
        HookManager hooks(ctx);
        hooks.initialize();
        hooks.enableHooks();
        return hooks.hasActiveHooks();
    }

    zygisk::Api* api_ = nullptr;
    JNIEnv* env_ = nullptr;
    std::optional<DeviceProfile> profile_;
};

} // namespace gameunlocker

REGISTER_ZYGISK_MODULE(gameunlocker::AppLifecycle)
REGISTER_ZYGISK_COMPANION(gameunlocker::companionHandler)
