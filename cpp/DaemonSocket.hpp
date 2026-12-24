#pragma once
#include <cstddef>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace gameunlocker {

constexpr char kDaemonSocketName[] = "gameunlocker_daemon";

// Abstract socket: sun_path[0] stays NUL and the length excludes any terminator.
inline socklen_t daemonAddress(struct sockaddr_un& addr) {
    addr = {};
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path + 1, kDaemonSocketName, sizeof(kDaemonSocketName));
    return static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + 1 + sizeof(kDaemonSocketName) - 1);
}

inline int connectDaemon() {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr{};
    const socklen_t len = daemonAddress(addr);
    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), len) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

} // namespace gameunlocker
