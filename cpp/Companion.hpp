#pragma once
#include "context.hpp"
#include <sys/types.h>

namespace gameunlocker {

class CompanionManager {
public:
    explicit CompanionManager(const Context& ctx) : ctx_(ctx) {}

    // Asks the root daemon to follow this process and tune while it is in use.
    bool startSession(uid_t uid) const;
private:
    const Context& ctx_;
};

void companionHandler(int fd);

} // namespace gameunlocker
