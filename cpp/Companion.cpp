#include "Companion.hpp"
#include "logger.hpp"
#include "raii.hpp"
#include <cctype>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace gameunlocker {

static void appendSessionLog(const char* msg) {
    struct stat st{};
    const char* logPath = "/data/adb/gameunlocker/logs/session.log";
    if (stat(logPath, &st) == 0 && st.st_size > (512 * 1024)) return;
    int fd = open(logPath, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) {
        mkdir("/data/adb/gameunlocker", 0755);
        mkdir("/data/adb/gameunlocker/logs", 0755);
        fd = open(logPath, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (fd < 0) return;
    }

    time_t now = time(nullptr);
    struct tm tmNow{};
    localtime_r(&now, &tmNow);
    char line[320];
    int len = snprintf(line, sizeof(line), "[%04d-%02d-%02d %02d:%02d:%02d] [Companion] %s\n",
                       tmNow.tm_year + 1900, tmNow.tm_mon + 1, tmNow.tm_mday,
                       tmNow.tm_hour, tmNow.tm_min, tmNow.tm_sec, msg);
    if (len > 0) {
        size_t writeLen = static_cast<size_t>(len) < sizeof(line) ? static_cast<size_t>(len) : sizeof(line) - 1;
        write(fd, line, writeLen);
    }
    close(fd);
}

CompanionManager::CompanionManager(const Context& ctx) : ctx_(ctx) {}

bool CompanionManager::whitelistDaemon(uid_t targetUid) const {
    return executeCompanionCommand("whitelist_daemon:" + std::to_string(targetUid));
}

bool CompanionManager::executeCompanionCommand(const std::string& command) const {
    if (!ctx_.getApi()) return false;
    FdWrapper fd_conn(ctx_.getApi()->connectCompanion());
    if (!fd_conn.isValid()) {
        LOGW("CompanionManager: Failed to connect to companion");
        return false;
    }
    ssize_t written = write(fd_conn.get(), command.c_str(), command.size());
    return written == static_cast<ssize_t>(command.size());
}

void companionHandler(int fd) {
    char buffer[256];
    ssize_t bytes = read(fd, buffer, sizeof(buffer) - 1);
    if (bytes <= 0) return;
    buffer[bytes] = '\0';

    std::string command(buffer, static_cast<size_t>(bytes));
    if (command.rfind("whitelist_daemon:", 0) == 0) {
        std::string uidStr = command.substr(17);
        bool validUid = !uidStr.empty();
        for (unsigned char c : uidStr) {
            if (!std::isdigit(c)) {
                validUid = false;
                break;
            }
        }
        if (!validUid) {
            LOGW("Companion: Rejected invalid UID in whitelist_daemon: %s", uidStr.c_str());
            return;
        }

        int sock = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (sock >= 0) {
            struct sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            const char* socket_name = "@gameunlocker_daemon";
            addr.sun_path[0] = '\0';
            strncpy(addr.sun_path + 1, socket_name + 1, sizeof(addr.sun_path) - 2);

            const int len = static_cast<int>(
                offsetof(struct sockaddr_un, sun_path) + strlen(socket_name + 1) + 1
            );
            if (connect(sock, reinterpret_cast<struct sockaddr*>(&addr), len) == 0) {
                std::string wlCmd = "WHITELIST:" + uidStr;
                write(sock, wlCmd.c_str(), wlCmd.size());
                LOGI("Companion: Sent whitelist command for uid %s", uidStr.c_str());
                char logMsg[96];
                snprintf(logMsg, sizeof(logMsg), "Whitelisted app uid %s", uidStr.c_str());
                appendSessionLog(logMsg);
            } else {
                LOGW("Companion: Failed to connect to controller daemon to whitelist uid %s", uidStr.c_str());
            }
            close(sock);
        }
        return;
    }

    LOGW("Companion: Unknown command: %s", command.c_str());
}

} // namespace gameunlocker
