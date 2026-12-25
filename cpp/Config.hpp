#pragma once
#include <string>
#include <optional>
#include "context.hpp"
#include "ConfigData.hpp"
#include "RoutingEngine.hpp"

namespace gameunlocker {

class ConfigManager {
public:

    // Returns false if the config could not be read or has nothing about this app.
    static bool loadFor(const Context& ctx, const std::string& appName);

    static bool isAppBlacklisted(const std::string& appName);

    static bool isCpuSpoofApp(const std::string& appName);

    static bool isGpuSpoofApp(const std::string& appName);

    static std::optional<DeviceProfile> getProfileForApp(const std::string& appName);
private:

    static GameUnlockerConfig config_;

    static RoutingEngine routingEngine_;

    static bool isLoaded_;

    static bool parseJson(const std::string& jsonString);
};
} 