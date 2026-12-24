#include "Companion.hpp"
#include "DaemonSocket.hpp"
#include "logger.hpp"
#include "raii.hpp"
#include <cstdint>
#include <cstdio>
#include <unistd.h>

namespace gameunlocker {

struct SessionRequest {
    uint32_t uid;
    int32_t pid;
};

bool CompanionManager::startSession(uid_t uid) const {
    FdWrapper companion(ctx_.getApi()->connectCompanion());
    if (!companion.isValid()) {
        LOGW("Companion: connection failed, performance mode is unavailable");
        return false;
    }
    const SessionRequest request{uid, getpid()};
    return write(companion.get(), &request, sizeof(request)) == sizeof(request);
}

// Runs as root, outside of the app.
void companionHandler(int fd) {
    SessionRequest request{};
    if (read(fd, &request, sizeof(request)) != sizeof(request)) return;

    FdWrapper daemon(connectDaemon());
    if (!daemon.isValid()) {
        LOGW("Companion: gu_controller is not running");
        return;
    }
    char command[64];
    const int len = snprintf(command, sizeof(command), "SESSION:%u:%d", request.uid, request.pid);
    if (write(daemon.get(), command, static_cast<size_t>(len)) != len) {
        LOGW("Companion: could not hand over pid %d", request.pid);
    }
}

} // namespace gameunlocker
