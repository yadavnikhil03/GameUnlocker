#pragma once
#include "ConfigData.hpp"
#include <cstddef>

namespace gameunlocker {

// Rewrites ro.* properties for the current process only. The pages holding the
// matching entries are swapped for private copies, so every libc reader sees
// the new value and nothing has to stay hooked. Call it after specialization.
class PropSpoof {
public:
    static size_t apply(const DeviceProfile& profile);
};

} // namespace gameunlocker
