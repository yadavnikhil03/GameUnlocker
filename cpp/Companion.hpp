#pragma once
#include "context.hpp"
#include <string>
#include <sys/types.h>

namespace gameunlocker {

class CompanionManager {
public:
    explicit CompanionManager(const Context& ctx);

    bool whitelistDaemon(uid_t targetUid) const;
private:
    const Context& ctx_;

    bool executeCompanionCommand(const std::string& command) const;
};

void companionHandler(int fd);

} // namespace gameunlocker
