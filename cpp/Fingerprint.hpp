#pragma once
#include <string>

namespace gameunlocker {

// brand/product/device:release/id/incremental:type/tags
struct Fingerprint {
    std::string id;
    std::string incremental;
    std::string type;
    std::string tags;

    static Fingerprint parse(const std::string& fp) {
        Fingerprint out;
        size_t pos = fp.find(':');
        if (pos == std::string::npos) return out;
        ++pos;
        auto next = [&](char delim) {
            if (pos == std::string::npos) return std::string();
            size_t end = fp.find(delim, pos);
            std::string part = fp.substr(pos, end == std::string::npos ? end : end - pos);
            pos = end == std::string::npos ? end : end + 1;
            return part;
        };
        next('/'); // The Android version is never changed.
        out.id = next('/');
        out.incremental = next(':');
        out.type = next('/');
        out.tags = next('/');
        return out;
    }
};

} // namespace gameunlocker
