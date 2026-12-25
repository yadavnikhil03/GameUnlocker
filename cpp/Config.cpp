#include "Config.hpp"
#include "raii.hpp"
#include "logger.hpp"
#include <nlohmann/json.hpp>
#include <fcntl.h>
#include <cerrno>
#include <cstring>
#include <vector>

using json = nlohmann::json;

namespace gameunlocker {
GameUnlockerConfig ConfigManager::config_;
RoutingEngine ConfigManager::routingEngine_;

bool ConfigManager::isLoaded_ = false;

// This runs in every app that starts, and most of them are in no list. Searching
// the text costs about a fifth of parsing it.
static bool mayMention(const std::string& json, const std::string& appName) {
    if (json.find('"' + appName + '"') != std::string::npos) return true;
    for (const char* type : {"\"prefix\"", "\"suffix\"", "\"wildcard\""}) {
        if (json.find(type) != std::string::npos) return true;
    }
    return false;
}

bool ConfigManager::loadFor(const Context& ctx, const std::string& appName) {
    if (isLoaded_) return true;
    FdWrapper dirFd(ctx.getModuleDirFd());
    if (!dirFd.isValid()) {
        LOGE("Config: module dir fd is invalid");
        return false;
    }
    FdWrapper fd(openat(dirFd.get(), "config.json", O_RDONLY | O_CLOEXEC));
    if (!fd.isValid()) {
        LOGE("Config: could not open config.json: %s", strerror(errno));
        return false;
    }

    std::string raw;
    raw.reserve(16384);
    char chunk[4096];
    ssize_t bytes;
    const size_t kMaxConfigSize = 1048576;
    while ((bytes = read(fd.get(), chunk, sizeof(chunk))) > 0) {
        raw.append(chunk, static_cast<size_t>(bytes));
        if (raw.size() > kMaxConfigSize) {
            LOGE("Config: config.json exceeds size limit");
            return false;
        }
    }
    if (raw.empty()) {
        LOGE("Config: config.json is empty or could not be read");
        return false;
    }
    if (!mayMention(raw, appName)) return false;
    isLoaded_ = parseJson(raw);
    return isLoaded_;
}

bool ConfigManager::parseJson(const std::string& jsonString) {
    try {
        json j = json::parse(jsonString);
        auto readStr = [](const json& obj, const char* field, std::string& out) {
            if (obj.contains(field) && obj[field].is_string()) {
                out = obj[field].get<std::string>();
            }
        };

        if (j.contains("profiles") && j["profiles"].is_object()) {
            for (auto& [key, val] : j["profiles"].items()) {
                if (!val.is_object()) continue;
                DeviceProfile profile;
                readStr(val, "MANUFACTURER",     profile.manufacturer);
                readStr(val, "BRAND",            profile.brand);
                readStr(val, "MODEL",            profile.model);
                readStr(val, "DEVICE",           profile.device);
                readStr(val, "PRODUCT",          profile.product);
                readStr(val, "FINGERPRINT",      profile.fingerprint);
                readStr(val, "BOARD",            profile.board);
                readStr(val, "HARDWARE",         profile.hardware);
                readStr(val, "GL_VENDOR",        profile.gl_vendor);
                readStr(val, "GL_RENDERER",      profile.gl_renderer);
                readStr(val, "SOC_MODEL",        profile.soc_model);
                readStr(val, "SOC_MANUFACTURER", profile.soc_manufacturer);
                readStr(val, "SOC_ID",           profile.soc_id);
                readStr(val, "ANDROID_VERSION",  profile.android_version);
                readStr(val, "SECURITY_PATCH",   profile.security_patch);
                config_.profiles[key] = profile;
            }
        }
        if (j.contains("routing_rules") && j["routing_rules"].is_array()) {
            for (const auto& ruleJson : j["routing_rules"]) {
                if (!ruleJson.is_object() || !ruleJson.contains("type") || !ruleJson["type"].is_string() ||
                    !ruleJson.contains("pattern") || !ruleJson["pattern"].is_string() ||
                    !ruleJson.contains("profile") || !ruleJson["profile"].is_string() ||
                    !ruleJson.contains("priority") || !ruleJson["priority"].is_number()) {
                    LOGW("Config: skipping malformed routing rule");
                    continue;
                }
                RoutingRule rule;

                std::string typeStr = ruleJson["type"].get<std::string>();
                if (typeStr == "exact") rule.type = MatchType::EXACT;
                else if (typeStr == "prefix") rule.type = MatchType::PREFIX;
                else if (typeStr == "suffix") rule.type = MatchType::SUFFIX;
                else if (typeStr == "wildcard") rule.type = MatchType::WILDCARD;
                else {
                    LOGW("Config: skipping routing rule with unknown type '%s'", typeStr.c_str());
                    continue;
                }
                rule.pattern = ruleJson["pattern"].get<std::string>();
                rule.profile = ruleJson["profile"].get<std::string>();
                rule.priority = ruleJson["priority"].get<int>();
                routingEngine_.addRule(rule);
            }
            routingEngine_.sortRules();
        }
        if (j.contains("cpu_spoof") && j["cpu_spoof"].is_object()) {
            if (j["cpu_spoof"].contains("with_cpu") && j["cpu_spoof"]["with_cpu"].is_array()) {
                for (const auto& pkg : j["cpu_spoof"]["with_cpu"]) {
                    if (pkg.is_string()) {
                        config_.cpuSpoofApps.insert(pkg.get<std::string>());
                    }
                }
            }
            if (j["cpu_spoof"].contains("blacklist") && j["cpu_spoof"]["blacklist"].is_array()) {
                for (const auto& pkg : j["cpu_spoof"]["blacklist"]) {
                    if (pkg.is_string()) {
                        config_.blacklistedApps.insert(pkg.get<std::string>());
                    }
                }
            }
        }
        if (j.contains("gpu_spoof") && j["gpu_spoof"].is_array()) {
            for (const auto& pkg : j["gpu_spoof"]) {
                if (pkg.is_string()) config_.gpuSpoofApps.insert(pkg.get<std::string>());
            }
        }
        return !config_.profiles.empty() || !config_.cpuSpoofApps.empty() || !config_.blacklistedApps.empty() || j.contains("routing_rules");
    } catch (const json::parse_error& e) {
        LOGE("Failed to parse config.json: %s", e.what());
        return false;
    } catch (const json::type_error& e) {
        LOGE("Type error in config.json: %s", e.what());
        return false;
    } catch (const std::exception& e) {
        LOGE("Error processing config.json: %s", e.what());
        return false;
    }
}

bool ConfigManager::isAppBlacklisted(const std::string& appName) {
    if (!isLoaded_) return false;
    return config_.blacklistedApps.find(appName) != config_.blacklistedApps.end();
}

bool ConfigManager::isCpuSpoofApp(const std::string& appName) {
    if (!isLoaded_) return false;
    return config_.cpuSpoofApps.find(appName) != config_.cpuSpoofApps.end();
}

bool ConfigManager::isGpuSpoofApp(const std::string& appName) {
    return isLoaded_ && config_.gpuSpoofApps.count(appName) > 0;
}

std::optional<DeviceProfile> ConfigManager::getProfileForApp(const std::string& appName) {
    if (!isLoaded_) return std::nullopt;
    auto profileNameOpt = routingEngine_.resolveProfile(appName);
    if (profileNameOpt.has_value()) {
        auto profileIt = config_.profiles.find(profileNameOpt.value());
        if (profileIt != config_.profiles.end()) {
            return profileIt->second;
        }
    }
    return std::nullopt;
}
} 