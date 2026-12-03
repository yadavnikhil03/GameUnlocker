#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstring>
#include <cerrno>
#include <cstdlib>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/system_properties.h>
#include <android/log.h>
#include <fcntl.h>
#include <csignal>
#include <cctype>
#include <cstdarg>
#include <ctime>
#include <sys/stat.h>
#include <unordered_set>
#include "SelinuxCompat.hpp"

#define LOG_TAG "GameUnlocker"
#define GU_LOG_PATH "/data/adb/gameunlocker/logs/session.log"
#define GU_LOG_MAX_BYTES (512 * 1024)

static std::mutex g_log_mutex;

static void daemonLog(int prio, const char* fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    __android_log_print(prio, LOG_TAG, "[Daemon] %s", msg);

    std::lock_guard<std::mutex> lock(g_log_mutex);
    struct stat st{};
    if (stat(GU_LOG_PATH, &st) == 0 && st.st_size > GU_LOG_MAX_BYTES) {
        return;
    }
    int fd = open(GU_LOG_PATH, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) {
        mkdir("/data/adb/gameunlocker", 0755);
        mkdir("/data/adb/gameunlocker/logs", 0755);
        fd = open(GU_LOG_PATH, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (fd < 0) return;
    }

    time_t now = time(nullptr);
    struct tm tmNow{};
    localtime_r(&now, &tmNow);
    char line[600];
    int len = snprintf(line, sizeof(line), "[%04d-%02d-%02d %02d:%02d:%02d] [Daemon] %s\n",
                       tmNow.tm_year + 1900, tmNow.tm_mon + 1, tmNow.tm_mday,
                       tmNow.tm_hour, tmNow.tm_min, tmNow.tm_sec, msg);
    if (len > 0) {
        size_t writeLen = static_cast<size_t>(len) < sizeof(line) ? static_cast<size_t>(len) : sizeof(line) - 1;
        write(fd, line, writeLen);
    }
    close(fd);
}

#define LOGI(...) daemonLog(ANDROID_LOG_INFO,  __VA_ARGS__)
#define LOGE(...) daemonLog(ANDROID_LOG_ERROR, __VA_ARGS__)
#define LOGW(...) daemonLog(ANDROID_LOG_WARN,  __VA_ARGS__)
#define SOCKET_NAME "@gameunlocker_daemon"
#define MAX_SYSFS_PATH 256
#define MAX_WHITELISTED_UIDS 64

static std::atomic<int>   g_active_clients(0);
static std::unordered_set<uid_t> g_whitelisted_uids;
static std::mutex         g_uid_mutex;
static std::mutex         g_perf_mutex;
static bool               g_perf_active = false;

static std::string g_saved_gpu_mode;
static std::string g_saved_kgsl_governor;
static std::string g_saved_kgsl_min_freq;
static std::string g_saved_kgsl_idle_timer;
static std::string g_saved_swappiness;
static std::string g_saved_up_rate[8];
static std::string g_saved_down_rate[8];

static std::string getProp(const char* name) {
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(name, value);
    return std::string(value);
}

static void setPropSafe(const char* name, const char* value) {
    if (__system_property_set(name, value) != 0) {
        LOGW("__system_property_set failed for %s", name);
    }
}

static bool isQualcomm() {

    std::string hw = getProp("ro.hardware");

    static const char* const QTI_HW[] = {
        "qcom", "kalama", "taro", "lahaina", "shima", "crow",
        "cape", "uksi", "napa", "pineapple", "sun", nullptr
    };
    for (int i = 0; QTI_HW[i]; ++i) {
        if (hw.find(QTI_HW[i]) != std::string::npos) return true;
    }

    std::string board = getProp("ro.board.platform");
    if (!board.empty() && (board[0] == 's' || board.find("msm") == 0 ||
                            board.find("qcom") == 0)) {
        return true;
    }
    return false;
}

static std::string findKgslPath() {

    static const char* const KGSL_PATHS[] = {
        "/sys/class/kgsl/kgsl-3d0",
        "/sys/kernel/gpu/gpu0",
        nullptr
    };
    for (int i = 0; KGSL_PATHS[i]; ++i) {
        struct stat st{};
        if (stat(KGSL_PATHS[i], &st) == 0) return KGSL_PATHS[i];
    }
    return {};
}

static void applyPerfMode() {
    std::lock_guard<std::mutex> lock(g_perf_mutex);
    if (g_perf_active) return;
    g_perf_active = true;

    LOGI("Applying performance mode (active_clients=%d)", g_active_clients.load());
    if (isQualcomm()) {
        g_saved_gpu_mode = getProp("vendor.gpu.mode");
        setPropSafe("vendor.gpu.mode", "performance");
        setPropSafe("vendor.thermal.gaming.mode", "1");

        std::string kgsl = findKgslPath();
        if (!kgsl.empty()) {
            char buf[64] = {0};

            std::string gov_path = kgsl + "/devfreq/governor";
            if (gameunlocker::selinux::safe_sysfs_read(gov_path.c_str(), buf, sizeof(buf))) {
                g_saved_kgsl_governor = buf;
            }
            auto result = gameunlocker::selinux::safe_sysfs_write(gov_path.c_str(), "performance");
            if (result == gameunlocker::selinux::SysfsWriteResult::DENIED) {
                LOGW("Cannot set Adreno governor (SELinux). Using props fallback.");
                setPropSafe("debug.adreno.gov", "performance");
            }

            std::string min_freq_path = kgsl + "/devfreq/min_freq";
            if (gameunlocker::selinux::safe_sysfs_read(min_freq_path.c_str(), buf, sizeof(buf))) {
                g_saved_kgsl_min_freq = buf;
            }
            std::string max_freq_path = kgsl + "/devfreq/max_freq";
            std::string avail_path = kgsl + "/devfreq/available_frequencies";
            if (gameunlocker::selinux::safe_sysfs_read(max_freq_path.c_str(), buf, sizeof(buf))) {
                long max_freq = std::strtol(buf, nullptr, 10);
                char avail_buf[512] = {0};
                if (max_freq > 0 && gameunlocker::selinux::safe_sysfs_read(avail_path.c_str(), avail_buf, sizeof(avail_buf))) {
                    long target = max_freq / 2;
                    long chosen = 0;
                    char* tok = std::strtok(avail_buf, " \t\n");
                    while (tok) {
                        long f = std::strtol(tok, nullptr, 10);
                        if (f >= target && f <= max_freq && (chosen == 0 || f < chosen)) {
                            chosen = f;
                        }
                        tok = std::strtok(nullptr, " \t\n");
                    }
                    if (chosen > 0) {
                        gameunlocker::selinux::safe_sysfs_write_int(min_freq_path.c_str(), chosen);
                    }
                }
            }

            std::string idle_path = kgsl + "/idle_timer";
            if (gameunlocker::selinux::safe_sysfs_read(idle_path.c_str(), buf, sizeof(buf))) {
                g_saved_kgsl_idle_timer = buf;
            }
            gameunlocker::selinux::safe_sysfs_write(idle_path.c_str(), "80");
            LOGI("Adreno performance mode applied (%s)", kgsl.c_str());
        }
    }
    for (int i = 0; i < 8; ++i) {
        char path[128];
        char buf[32] = {0};
        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpufreq/policy%d/schedutil/up_rate_limit_us", i);
        if (gameunlocker::selinux::safe_sysfs_read(path, buf, sizeof(buf))) {
            g_saved_up_rate[i] = buf;
        }
        gameunlocker::selinux::safe_sysfs_write(path, "500");

        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpufreq/policy%d/schedutil/down_rate_limit_us", i);
        if (gameunlocker::selinux::safe_sysfs_read(path, buf, sizeof(buf))) {
            g_saved_down_rate[i] = buf;
        }
        gameunlocker::selinux::safe_sysfs_write(path, "20000");
    }
    char swap_buf[32] = {0};
    if (gameunlocker::selinux::safe_sysfs_read("/proc/sys/vm/swappiness", swap_buf, sizeof(swap_buf))) {
        g_saved_swappiness = swap_buf;
    }
    gameunlocker::selinux::safe_sysfs_write("/proc/sys/vm/swappiness", "5");
}

static void restorePerfMode() {
    std::lock_guard<std::mutex> lock(g_perf_mutex);
    if (!g_perf_active) return;
    g_perf_active = false;

    LOGI("Restoring baseline (active_clients=%d)", g_active_clients.load());
    if (isQualcomm()) {
        if (!g_saved_gpu_mode.empty()) {
            setPropSafe("vendor.gpu.mode", g_saved_gpu_mode.c_str());
        } else {
            setPropSafe("vendor.gpu.mode", "normal");
        }
        setPropSafe("vendor.thermal.gaming.mode", "0");

        std::string kgsl = findKgslPath();
        if (!kgsl.empty()) {
            if (!g_saved_kgsl_governor.empty()) {
                gameunlocker::selinux::safe_sysfs_write(
                    (kgsl + "/devfreq/governor").c_str(),
                    g_saved_kgsl_governor.c_str()
                );
            }
            if (!g_saved_kgsl_min_freq.empty()) {
                gameunlocker::selinux::safe_sysfs_write(
                    (kgsl + "/devfreq/min_freq").c_str(),
                    g_saved_kgsl_min_freq.c_str()
                );
            } else {
                std::string avail_path = kgsl + "/devfreq/available_frequencies";
                char avail_buf[512] = {0};
                if (gameunlocker::selinux::safe_sysfs_read(avail_path.c_str(), avail_buf, sizeof(avail_buf))) {
                    long min_freq = 0;
                    char* tok = std::strtok(avail_buf, " \t\n");
                    while (tok) {
                        long f = std::strtol(tok, nullptr, 10);
                        if (f > 0 && (min_freq == 0 || f < min_freq)) min_freq = f;
                        tok = std::strtok(nullptr, " \t\n");
                    }
                    if (min_freq > 0) {
                        gameunlocker::selinux::safe_sysfs_write_int(
                            (kgsl + "/devfreq/min_freq").c_str(), min_freq
                        );
                    }
                }
            }
            if (!g_saved_kgsl_idle_timer.empty()) {
                gameunlocker::selinux::safe_sysfs_write(
                    (kgsl + "/idle_timer").c_str(),
                    g_saved_kgsl_idle_timer.c_str()
                );
            }
        }
    }
    for (int i = 0; i < 8; ++i) {
        char path[128];
        if (!g_saved_up_rate[i].empty()) {
            snprintf(path, sizeof(path),
                     "/sys/devices/system/cpu/cpufreq/policy%d/schedutil/up_rate_limit_us", i);
            gameunlocker::selinux::safe_sysfs_write(path, g_saved_up_rate[i].c_str());
        }
        if (!g_saved_down_rate[i].empty()) {
            snprintf(path, sizeof(path),
                     "/sys/devices/system/cpu/cpufreq/policy%d/schedutil/down_rate_limit_us", i);
            gameunlocker::selinux::safe_sysfs_write(path, g_saved_down_rate[i].c_str());
        }
    }
    if (!g_saved_swappiness.empty()) {
        gameunlocker::selinux::safe_sysfs_write("/proc/sys/vm/swappiness", g_saved_swappiness.c_str());
    }
}

static void handleClient(int client_fd) {
    struct ucred ucred{};
    socklen_t ucred_len = sizeof(ucred);
    if (getsockopt(client_fd, SOL_SOCKET, SO_PEERCRED, &ucred, &ucred_len) < 0) {
        LOGE("getsockopt SO_PEERCRED failed: %s", strerror(errno));
        close(client_fd);
        return;
    }
    char buf[512];
    ssize_t bytes = read(client_fd, buf, sizeof(buf) - 1);
    if (bytes <= 0) {
        close(client_fd);
        return;
    }
    buf[bytes] = '\0';
    if (bytes > 0 && buf[bytes - 1] == '\n') buf[bytes - 1] = '\0';

    std::string command(buf);
    if (command.rfind("WHITELIST:", 0) == 0) {
        if (ucred.uid != 0) {
            LOGW("Non-root (uid %d) attempted WHITELIST — rejected", ucred.uid);
            close(client_fd);
            return;
        }
        std::string uidStr = command.substr(10);
        bool valid = !uidStr.empty();
        for (char c : uidStr) {
            if (!std::isdigit(static_cast<unsigned char>(c))) { valid = false; break; }
        }
        if (!valid) {
            LOGE("Invalid UID in WHITELIST command: %s", command.c_str());
            close(client_fd);
            return;
        }
        errno = 0;
        char* endptr = nullptr;
        unsigned long parsed = std::strtoul(uidStr.c_str(), &endptr, 10);
        if (errno != 0 || endptr == uidStr.c_str() || *endptr != '\0') {
            LOGE("Invalid UID in WHITELIST command: %s", command.c_str());
            close(client_fd);
            return;
        }
        uid_t target_uid = static_cast<uid_t>(parsed);
        if (target_uid < 10000) {
            LOGW("Rejected non-app UID in WHITELIST command: %u", (unsigned)target_uid);
            close(client_fd);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(g_uid_mutex);
            if (g_whitelisted_uids.size() < MAX_WHITELISTED_UIDS) {
                g_whitelisted_uids.insert(target_uid);
                LOGI("Whitelisted UID: %u", (unsigned)target_uid);
            } else {
                LOGW("Whitelist at capacity (%d), rejecting UID %u",
                     MAX_WHITELISTED_UIDS, (unsigned)target_uid);
            }
        }
        close(client_fd);
        return;
    }
    if (command == "CONNECT") {

        bool allowed = (ucred.uid == 0);
        if (!allowed) {

            std::lock_guard<std::mutex> lock(g_uid_mutex);
            allowed = g_whitelisted_uids.count(ucred.uid) > 0;
        }
        if (!allowed) {
            LOGW("Unauthorized CONNECT from uid %u", (unsigned)ucred.uid);
            close(client_fd);
            return;
        }
        if (g_active_clients.fetch_add(1) == 0) {
            applyPerfMode();
        }
        LOGI("Game connected (uid=%u). Active sessions: %d",
             (unsigned)ucred.uid, g_active_clients.load());
        char ping[16];
        while (read(client_fd, ping, sizeof(ping)) > 0) {}

        int remaining = g_active_clients.fetch_sub(1) - 1;
        LOGI("Game disconnected (uid=%u). Remaining sessions: %d",
             (unsigned)ucred.uid, remaining);
        if (remaining == 0) {
            restorePerfMode();
        }
        close(client_fd);
        return;
    }
    LOGW("Unknown command from uid=%u: %s", (unsigned)ucred.uid, command.c_str());
    close(client_fd);
}

int main() {
    LOGI("GameUnlocker daemon starting (pid=%d)", getpid());
    g_saved_gpu_mode = getProp("vendor.gpu.mode");

    int server_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (server_fd < 0) {
        LOGE("socket() failed: %s", strerror(errno));
        return 1;
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    addr.sun_path[0] = '\0';  
    strncpy(addr.sun_path + 1, &SOCKET_NAME[1], sizeof(addr.sun_path) - 2);
    const int addr_len = static_cast<int>(
        offsetof(struct sockaddr_un, sun_path) + strlen(&SOCKET_NAME[1]) + 1
    );

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    if (bind(server_fd, reinterpret_cast<sockaddr*>(&addr), addr_len) < 0) {
        LOGE("bind() failed: %s", strerror(errno));
        close(server_fd);
        return 1;
    }
    if (listen(server_fd, 16) < 0) {
        LOGE("listen() failed: %s", strerror(errno));
        close(server_fd);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    LOGI("Listening on abstract socket: %s", SOCKET_NAME);
    while (true) {

        int client_fd = accept(server_fd, nullptr, nullptr);
        if (client_fd >= 0) {

            std::thread(handleClient, client_fd).detach();
        } else if (errno != EINTR) {
            LOGE("accept() error: %s", strerror(errno));
        }
    }
    close(server_fd);
    return 0;
}