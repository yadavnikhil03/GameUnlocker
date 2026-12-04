#include "RoutingEngine.hpp"
#include <algorithm>

namespace gameunlocker {

static constexpr size_t kMaxCacheEntries = 512;

void RoutingEngine::putCache(const std::string& pkg, const std::string& profile) {
    if (cache_.size() >= kMaxCacheEntries) {
        cache_.clear();
    }
    cache_[pkg] = profile;
}

void RoutingEngine::addRule(const RoutingRule& rule) {
    rules_.push_back(rule);
}

void RoutingEngine::sortRules() {

    std::sort(rules_.begin(), rules_.end());
}

static bool wildcardMatch(std::string_view pattern, std::string_view text) {
    size_t p = 0, t = 0, star = std::string_view::npos, match = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == text[t] || pattern[p] == '?')) {
            ++p; ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            match = t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++match;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

bool RoutingEngine::matchRule(const RoutingRule& rule, std::string_view pkg) const {
    switch (rule.type) {
        case MatchType::EXACT:
            return pkg == rule.pattern;
        case MatchType::PREFIX:
            return pkg.length() >= rule.pattern.length() &&
                   pkg.substr(0, rule.pattern.length()) == rule.pattern;
        case MatchType::SUFFIX:
            return pkg.length() >= rule.pattern.length() &&
                   pkg.substr(pkg.length() - rule.pattern.length()) == rule.pattern;
        case MatchType::WILDCARD:
            return wildcardMatch(rule.pattern, pkg);
        default:
            return false;
    }
}

bool RoutingEngine::isSystemPackage(std::string_view pkg) {
    if (pkg.empty()) return true;
    if (pkg[0] == '/') return true;
    if (pkg.find('.') == std::string_view::npos) return true;

    static constexpr std::string_view kReservedPrefixes[] = {
        "android", "com.android", "com.google.android", "com.miui", "com.xiaomi",
        "com.android.systemui", "com.android.settings", "com.android.phone",
        "com.android.permissioncontroller", "com.android.vending", "com.sec.android",
        "com.samsung.android", "com.oplus", "com.oneplus", "com.qualcomm",
        "com.mediatek", "org.codeaurora", "com.huawei", "com.oppo",
        "com.coloros", "com.heytap", "com.vivo", "com.iqoo", "com.bbk",
        "miui", "org.lineageos", "com.android.shell", "com.android.providers",
        "com.android.inputmethod", "com.android.contacts", "com.android.mms",
        "com.android.calendar", "com.android.camera", "com.android.deskclock",
        "com.android.email", "com.android.calculator", "com.android.nfc",
        "com.android.bluetooth", "com.android.wallpaper",
        "com.topjohnwu.magisk", "me.weishu.kernelsu", "me.bmax.apatch",
        "io.github.a13e300.ksuwebui", "io.github.huskydg.magisk",
        "org.lsposed.manager"
    };
    for (auto prefix : kReservedPrefixes) {
        if (pkg == prefix) return true;
        if (pkg.size() > prefix.size() &&
            pkg.compare(0, prefix.size(), prefix) == 0 &&
            pkg[prefix.size()] == '.') return true;
    }
    return false;
}

std::optional<std::string> RoutingEngine::resolveProfile(std::string_view packageName) {

    std::string pkgStr(packageName);
    if (isSystemPackage(packageName)) {
        return std::nullopt;
    }
    {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        auto it = cache_.find(pkgStr);
        if (it != cache_.end()) {
            if (it->second.empty()) return std::nullopt;
            return it->second;
        }
    }
    for (const auto& rule : rules_) {
        if (matchRule(rule, packageName)) {

            std::lock_guard<std::mutex> lock(cacheMutex_);
            putCache(pkgStr, rule.profile);
            return rule.profile;
        }
    }
    {
        std::lock_guard<std::mutex> lock(cacheMutex_);
        putCache(pkgStr, "");
    }
    return std::nullopt;
}
} 