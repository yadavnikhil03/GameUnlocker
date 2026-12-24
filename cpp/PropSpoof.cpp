#include "PropSpoof.hpp"
#include "Fingerprint.hpp"
#include "logger.hpp"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <unistd.h>
#include <vector>

namespace gameunlocker {

namespace {

// Mirrors bionic's prop_info (system_properties/include/system_properties/prop_info.h).
struct PropEntry {
    std::atomic<uint32_t> serial;
    char value[PROP_VALUE_MAX];
    char name[1];
};
static_assert(offsetof(PropEntry, name) == 96, "unexpected prop_info layout");

constexpr uint32_t kLongFlag = 1u << 16;

struct Patch {
    PropEntry* entry;
    std::string value;
};

struct Collector {
    const DeviceProfile& profile;
    Fingerprint fingerprint;
    std::vector<Patch> patches;
};

bool startsWith(std::string_view s, std::string_view prefix) {
    return s.compare(0, prefix.size(), prefix) == 0;
}

bool endsWith(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// ro.hardware, ro.board.platform and ro.product.board are left alone on purpose:
// the EGL, Vulkan and gralloc loaders use them to pick the driver to open.
const std::string* valueFor(std::string_view name, const DeviceProfile& p, const Fingerprint& fp) {
    if (name == "ro.soc.model" || name == "ro.vendor.qti.soc_name") return &p.soc_model;
    if (name == "ro.soc.manufacturer") return &p.soc_manufacturer;
    if (name == "ro.vendor.qti.soc_id") return &p.soc_id;
    if (name == "ro.build.product") return &p.device;
    if (name == "ro.build.display.id") return &fp.id;

    if (startsWith(name, "ro.product.")) {
        if (endsWith(name, ".manufacturer")) return &p.manufacturer;
        if (endsWith(name, ".model") || endsWith(name, ".marketname")) return &p.model;
        if (endsWith(name, ".brand")) return &p.brand;
        if (endsWith(name, ".device")) return &p.device;
        if (endsWith(name, ".name")) return &p.product;
        return nullptr;
    }

    // ro.build.* and its per-partition copies such as ro.vendor.build.*
    if (name.find(".build.") == std::string_view::npos) return nullptr;
    if (endsWith(name, ".fingerprint")) return &p.fingerprint;
    if (endsWith(name, ".security_patch")) return &p.security_patch;
    if (endsWith(name, ".build.version.release") || endsWith(name, ".build.version.release_or_codename")) {
        return p.android_version.empty() ? &fp.release : &p.android_version;
    }
    if (endsWith(name, ".build.version.incremental")) return &fp.incremental;
    if (endsWith(name, ".build.id")) return &fp.id;
    if (endsWith(name, ".build.type")) return &fp.type;
    if (endsWith(name, ".build.tags")) return &fp.tags;
    return nullptr;
}

// Only touch entries whose raw memory agrees with what libc reports, so a
// future layout change turns into a no-op instead of corrupted properties.
bool layoutMatches(const PropEntry* entry, const char* name, const char* value) {
    if (strcmp(entry->name, name) != 0) return false;
    const uint32_t serial = entry->serial.load(std::memory_order_relaxed);
    if (serial & kLongFlag) return true;
    const size_t len = serial >> 24;
    return len < PROP_VALUE_MAX && len == strlen(value) && memcmp(entry->value, value, len + 1) == 0;
}

void collect(const prop_info* pi, void* cookie) {
    struct Read {
        Collector* collector;
        const prop_info* pi;
    } read{static_cast<Collector*>(cookie), pi};

    __system_property_read_callback(pi, [](void* arg, const char* name, const char* value, uint32_t) {
        auto* r = static_cast<Read*>(arg);
        if (!startsWith(name, "ro.")) return;
        const std::string* wanted = valueFor(name, r->collector->profile, r->collector->fingerprint);
        if (!wanted || wanted->empty() || wanted->size() >= PROP_VALUE_MAX || *wanted == value) return;

        auto* entry = reinterpret_cast<PropEntry*>(const_cast<prop_info*>(r->pi));
        if (!layoutMatches(entry, name, value)) {
            LOGW("PropSpoof: unexpected layout for %s, skipping", name);
            return;
        }
        r->collector->patches.push_back({entry, *wanted});
    }, &read);
}

bool makePagePrivate(uintptr_t page, size_t pageSize) {
    void* copy = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (copy == MAP_FAILED) return false;
    memcpy(copy, reinterpret_cast<void*>(page), pageSize);
    // mremap replaces the shared page in one step, there is no unmapped window.
    if (mremap(copy, pageSize, pageSize, MREMAP_MAYMOVE | MREMAP_FIXED,
               reinterpret_cast<void*>(page)) == MAP_FAILED) {
        munmap(copy, pageSize);
        return false;
    }
    return true;
}

} // namespace

size_t PropSpoof::apply(const DeviceProfile& profile) {
    Collector collector{profile, Fingerprint::parse(profile.fingerprint), {}};
    __system_property_foreach(collect, &collector);

    const size_t pageSize = static_cast<size_t>(getpagesize());
    std::set<uintptr_t> pages;
    size_t applied = 0;
    for (const Patch& patch : collector.patches) {
        const auto start = reinterpret_cast<uintptr_t>(patch.entry);
        const uintptr_t last = start + offsetof(PropEntry, name) - 1;
        bool writable = true;
        for (uintptr_t page = start & ~(pageSize - 1); page <= last; page += pageSize) {
            if (pages.count(page)) continue;
            if (!makePagePrivate(page, pageSize)) {
                writable = false;
                break;
            }
            pages.insert(page);
        }
        if (!writable) continue;

        const uint32_t serial = patch.entry->serial.load(std::memory_order_relaxed);
        memset(patch.entry->value, 0, sizeof(patch.entry->value));
        memcpy(patch.entry->value, patch.value.data(), patch.value.size());
        patch.entry->serial.store((static_cast<uint32_t>(patch.value.size()) << 24) |
                                  (serial & 0x00ffffffu & ~kLongFlag),
                                  std::memory_order_release);
        ++applied;
    }
    for (uintptr_t page : pages) {
        mprotect(reinterpret_cast<void*>(page), pageSize, PROT_READ);
    }
    LOGI("PropSpoof: %zu of %zu properties updated", applied, collector.patches.size());
    return applied;
}

} // namespace gameunlocker
