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
#include <poll.h>
#include <android/log.h>
#include <fcntl.h>
#include <csignal>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <ctime>
#include <sys/stat.h>
#include <unordered_set>
#include <utility>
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

static std::atomic<int>   g_active_clients(0);
static std::unordered_set<uid_t> g_whitelisted_uids;
static std::mutex         g_uid_mutex;
static std::mutex         g_perf_mutex;
static bool               g_perf_active = false;
static bool               g_shutting_down = false;
static volatile std::sig_atomic_t g_stop_requested = 0;

struct PerfBaselineEntry {
    char kind;
    std::string key;
    std::string saved;
    std::string applied;
    bool armed = true;
};

static std::vector<PerfBaselineEntry> g_perf_baseline;
static constexpr const char* PERF_BASELINE_PATH = "/data/adb/gameunlocker/perf_baseline";

static void handleStopSignal(int) {
    g_stop_requested = 1;
}

static std::string getProp(const char* name) {
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(name, value);
    return std::string(value);
}

static bool setPropSafe(const char* name, const char* value) {
    if (__system_property_set(name, value) != 0) {
        LOGW("__system_property_set failed for %s", name);
        return false;
    }
    return true;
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

static bool readSmallFile(const char* path, std::string& value, size_t maxBytes, bool* missing = nullptr) {
    if (missing) *missing = false;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (missing && errno == ENOENT) *missing = true;
        return false;
    }

    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size < 0 ||
        static_cast<uint64_t>(st.st_size) > maxBytes) {
        close(fd);
        return false;
    }

    value.clear();
    char buffer[1024];
    while (true) {
        ssize_t bytes = read(fd, buffer, sizeof(buffer));
        if (bytes < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (bytes == 0) break;
        value.append(buffer, static_cast<size_t>(bytes));
        if (value.size() > maxBytes) {
            close(fd);
            return false;
        }
    }
    close(fd);
    return true;
}

static bool getBootId(std::string& bootId) {
    if (!readSmallFile("/proc/sys/kernel/random/boot_id", bootId, 128)) return false;
    while (!bootId.empty() && (bootId.back() == '\n' || bootId.back() == '\r')) {
        bootId.pop_back();
    }
    return !bootId.empty();
}

static std::string encodeHex(const std::string& value) {
    static const char digits[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (unsigned char c : value) {
        encoded.push_back(digits[c >> 4]);
        encoded.push_back(digits[c & 0x0f]);
    }
    return encoded;
}

static bool decodeHex(const std::string& encoded, std::string& value) {
    if ((encoded.size() & 1U) != 0) return false;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    value.clear();
    value.reserve(encoded.size() / 2);
    for (size_t i = 0; i < encoded.size(); i += 2) {
        int high = nibble(encoded[i]);
        int low = nibble(encoded[i + 1]);
        if (high < 0 || low < 0) return false;
        value.push_back(static_cast<char>((high << 4) | low));
    }
    return true;
}

static std::vector<std::string> splitFields(const std::string& line) {
    std::vector<std::string> fields;
    size_t start = 0;
    while (true) {
        size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return fields;
}

static bool isAllowedBaselineTarget(char kind, const std::string& key) {
    if (kind == 'P') {
        return key == "vendor.gpu.mode" ||
               key == "vendor.thermal.gaming.mode" ||
               key == "debug.adreno.gov";
    }
    if (kind != 'F') return false;

    if (key == "/proc/sys/vm/swappiness") return true;
    for (int i = 0; i < 8; ++i) {
        char path[160];
        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpufreq/policy%d/schedutil/up_rate_limit_us", i);
        if (key == path) return true;
        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpufreq/policy%d/schedutil/down_rate_limit_us", i);
        if (key == path) return true;
    }
    static const char* const GPU_ROOTS[] = {
        "/sys/class/kgsl/kgsl-3d0",
        "/sys/kernel/gpu/gpu0",
        nullptr
    };
    for (int i = 0; GPU_ROOTS[i]; ++i) {
        const std::string root = GPU_ROOTS[i];
        if (key == root + "/devfreq/governor" ||
            key == root + "/devfreq/min_freq" ||
            key == root + "/idle_timer") {
            return true;
        }
    }
    return false;
}

static bool writeAll(int fd, const std::string& value) {
    const char* cursor = value.data();
    size_t remaining = value.size();
    while (remaining > 0) {
        ssize_t written = write(fd, cursor, remaining);
        if (written < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (written == 0) return false;
        cursor += written;
        remaining -= static_cast<size_t>(written);
    }
    return true;
}

static bool writeBaselineState(const std::vector<PerfBaselineEntry>& entries) {
    std::string bootId;
    if (!getBootId(bootId)) {
        LOGE("Cannot persist performance baseline: boot ID unavailable");
        return false;
    }
    if (mkdir("/data/adb/gameunlocker", 0755) != 0 && errno != EEXIST) {
        LOGE("Cannot create performance state directory: %s", strerror(errno));
        return false;
    }

    std::string contents = "GU_PERF_BASELINE_V1\t" + encodeHex(bootId) + "\n";
    for (const auto& entry : entries) {
        if (!isAllowedBaselineTarget(entry.kind, entry.key)) return false;
        contents.push_back(entry.kind);
        contents.push_back('\t');
        contents += entry.key;
        contents.push_back('\t');
        contents += encodeHex(entry.saved);
        contents.push_back('\t');
        contents += encodeHex(entry.applied);
        contents.push_back('\t');
        contents.push_back(entry.armed ? '1' : '0');
        contents.push_back('\n');
    }

    char tempPath[256];
    snprintf(tempPath, sizeof(tempPath), "%s.tmp.%d", PERF_BASELINE_PATH, getpid());
    int fd = open(tempPath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        LOGE("Cannot create performance baseline: %s", strerror(errno));
        return false;
    }
    bool ok = writeAll(fd, contents) && fsync(fd) == 0;
    int closeResult = close(fd);
    if (!ok || closeResult != 0 || rename(tempPath, PERF_BASELINE_PATH) != 0) {
        int savedErrno = errno;
        unlink(tempPath);
        LOGE("Cannot commit performance baseline: %s", strerror(savedErrno));
        return false;
    }

    int dirFd = open("/data/adb/gameunlocker", O_RDONLY | O_CLOEXEC);
    if (dirFd < 0) {
        LOGE("Cannot open performance state directory for sync: %s", strerror(errno));
        return false;
    }
    ok = fsync(dirFd) == 0;
    close(dirFd);
    if (!ok) {
        LOGE("Cannot sync performance baseline directory");
        return false;
    }
    return true;
}

static bool parseBaselineState(const std::string& contents, std::string& bootId,
                               std::vector<PerfBaselineEntry>& entries) {
    size_t firstNewline = contents.find('\n');
    if (firstNewline == std::string::npos) return false;
    std::vector<std::string> header = splitFields(contents.substr(0, firstNewline));
    if (header.size() != 2 || header[0] != "GU_PERF_BASELINE_V1" ||
        !decodeHex(header[1], bootId) || bootId.empty()) {
        return false;
    }

    entries.clear();
    std::unordered_set<std::string> seen;
    size_t start = firstNewline + 1;
    while (start < contents.size()) {
        size_t end = contents.find('\n', start);
        if (end == std::string::npos) end = contents.size();
        if (end == start) return false;
        std::vector<std::string> fields = splitFields(contents.substr(start, end - start));
        if (fields.size() != 5 || fields[0].size() != 1 ||
            (fields[4] != "0" && fields[4] != "1")) {
            return false;
        }
        PerfBaselineEntry entry;
        entry.kind = fields[0][0];
        entry.key = fields[1];
        entry.armed = fields[4] == "1";
        if (!isAllowedBaselineTarget(entry.kind, entry.key) ||
            !decodeHex(fields[2], entry.saved) ||
            !decodeHex(fields[3], entry.applied) ||
            entry.saved.size() > 1024 || entry.applied.size() > 1024) {
            return false;
        }
        if (!seen.insert(std::string(1, entry.kind) + ":" + entry.key).second) return false;
        entries.push_back(std::move(entry));
        if (entries.size() > 32) return false;
        start = end + 1;
    }
    return true;
}

static bool restoreBaselineEntries(const std::vector<PerfBaselineEntry>& entries) {
    bool complete = true;
    for (const auto& entry : entries) {
        if (!entry.armed || entry.saved == entry.applied) continue;

        std::string current;
        if (entry.kind == 'P') {
            current = getProp(entry.key.c_str());
        } else {
            char buffer[2048] = {0};
            if (!gameunlocker::selinux::safe_sysfs_read(
                    entry.key.c_str(), buffer, sizeof(buffer))) {
                if (access(entry.key.c_str(), F_OK) == 0) {
                    LOGW("Cannot read performance value during restore: %s", entry.key.c_str());
                    complete = false;
                }
                continue;
            }
            current = buffer;
        }

        if (current == entry.saved) continue;
        if (current != entry.applied) {
            LOGI("Preserving externally changed performance value: %s", entry.key.c_str());
            continue;
        }

        if (entry.kind == 'P') {
            if (!setPropSafe(entry.key.c_str(), entry.saved.c_str())) complete = false;
        } else {
            auto result = gameunlocker::selinux::safe_sysfs_write(
                entry.key.c_str(), entry.saved.c_str());
            if (result != gameunlocker::selinux::SysfsWriteResult::OK &&
                result != gameunlocker::selinux::SysfsWriteResult::SKIPPED) {
                LOGW("Cannot restore performance value: %s", entry.key.c_str());
                complete = false;
            }
        }
    }
    return complete;
}

static bool restorePersistedBaseline() {
    std::string contents;
    bool missing = false;
    if (!readSmallFile(PERF_BASELINE_PATH, contents, 16384, &missing)) {
        if (missing) return true;
        LOGE("Cannot read persisted performance baseline");
        return false;
    }

    std::string savedBootId;
    std::vector<PerfBaselineEntry> entries;
    if (!parseBaselineState(contents, savedBootId, entries)) {
        LOGE("Persisted performance baseline is invalid; refusing unsafe restore");
        return false;
    }
    std::string currentBootId;
    if (!getBootId(currentBootId)) {
        LOGE("Cannot verify boot ID for persisted performance baseline");
        return false;
    }
    if (savedBootId != currentBootId) {
        if (unlink(PERF_BASELINE_PATH) != 0 && errno != ENOENT) {
            LOGE("Could not discard previous-boot performance baseline: %s", strerror(errno));
            return false;
        }
        LOGI("Discarded performance baseline from a previous boot");
        return true;
    }
    if (!restoreBaselineEntries(entries)) return false;
    if (unlink(PERF_BASELINE_PATH) != 0 && errno != ENOENT) {
        LOGE("Could not remove restored performance baseline: %s", strerror(errno));
        return false;
    }
    return true;
}

static int daemonSocketAddress(struct sockaddr_un& addr) {
    addr = {};
    addr.sun_family = AF_UNIX;
    addr.sun_path[0] = '\0';
    strncpy(addr.sun_path + 1, &SOCKET_NAME[1], sizeof(addr.sun_path) - 2);
    return static_cast<int>(
        offsetof(struct sockaddr_un, sun_path) + strlen(&SOCKET_NAME[1]) + 1
    );
}

static bool daemonIsRunning() {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;

    struct sockaddr_un addr{};
    int addr_len = daemonSocketAddress(addr);
    bool running = connect(fd, reinterpret_cast<sockaddr*>(&addr), addr_len) == 0;
    close(fd);
    return running;
}

static void applyPerfModeLocked() {
    if (g_perf_active) return;
    if (!restorePersistedBaseline()) {
        LOGW("Skipping performance mode because an earlier baseline could not be restored");
        return;
    }

    g_perf_baseline.clear();
    auto addProperty = [](const char* name, const char* applied, bool armed = true) {
        g_perf_baseline.push_back({'P', name, getProp(name), applied, armed});
    };
    auto addSysfs = [](const std::string& path, const std::string& applied) {
        char current[128] = {0};
        if (!gameunlocker::selinux::safe_sysfs_read(path.c_str(), current, sizeof(current))) {
            return false;
        }
        g_perf_baseline.push_back({'F', path, current, applied, true});
        return true;
    };

    std::string governorPath;
    if (isQualcomm()) {
        addProperty("vendor.gpu.mode", "performance");
        addProperty("vendor.thermal.gaming.mode", "1");

        std::string kgsl = findKgslPath();
        if (!kgsl.empty()) {
            char buf[64] = {0};
            governorPath = kgsl + "/devfreq/governor";
            if (addSysfs(governorPath, "performance")) {
                addProperty("debug.adreno.gov", "performance", false);
            } else {
                governorPath.clear();
            }

            std::string minFreqPath = kgsl + "/devfreq/min_freq";
            if (gameunlocker::selinux::safe_sysfs_read(minFreqPath.c_str(), buf, sizeof(buf))) {
                const std::string savedMinFreq = buf;
                std::string maxFreqPath = kgsl + "/devfreq/max_freq";
                std::string availablePath = kgsl + "/devfreq/available_frequencies";
                if (gameunlocker::selinux::safe_sysfs_read(maxFreqPath.c_str(), buf, sizeof(buf))) {
                    long maxFreq = std::strtol(buf, nullptr, 10);
                    char available[512] = {0};
                    if (maxFreq > 0 &&
                        gameunlocker::selinux::safe_sysfs_read(
                            availablePath.c_str(), available, sizeof(available))) {
                        long target = maxFreq / 2;
                        long chosen = 0;
                        char* token = std::strtok(available, " \t\n");
                        while (token) {
                            long frequency = std::strtol(token, nullptr, 10);
                            if (frequency >= target && frequency <= maxFreq &&
                                (chosen == 0 || frequency < chosen)) {
                                chosen = frequency;
                            }
                            token = std::strtok(nullptr, " \t\n");
                        }
                        if (chosen > 0) {
                            g_perf_baseline.push_back(
                                {'F', minFreqPath, savedMinFreq, std::to_string(chosen), true});
                        }
                    }
                }
            }

            addSysfs(kgsl + "/idle_timer", "80");
            LOGI("Adreno performance mode prepared (%s)", kgsl.c_str());
        }
    }
    for (int i = 0; i < 8; ++i) {
        char path[128];
        char buf[32] = {0};
        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpufreq/policy%d/schedutil/up_rate_limit_us", i);
        if (gameunlocker::selinux::safe_sysfs_read(path, buf, sizeof(buf))) {
            g_perf_baseline.push_back({'F', path, buf, "500", true});
        }

        snprintf(path, sizeof(path),
                 "/sys/devices/system/cpu/cpufreq/policy%d/schedutil/down_rate_limit_us", i);
        if (gameunlocker::selinux::safe_sysfs_read(path, buf, sizeof(buf))) {
            g_perf_baseline.push_back({'F', path, buf, "20000", true});
        }
    }
    char swap_buf[32] = {0};
    if (gameunlocker::selinux::safe_sysfs_read("/proc/sys/vm/swappiness", swap_buf, sizeof(swap_buf))) {
        g_perf_baseline.push_back({'F', "/proc/sys/vm/swappiness", swap_buf, "5", true});
    }

    if (g_perf_baseline.empty()) {
        LOGW("No readable performance controls found; tuning was not applied");
        return;
    }
    if (!writeBaselineState(g_perf_baseline)) {
        g_perf_baseline.clear();
        LOGE("Performance tuning skipped because its baseline could not be saved");
        return;
    }

    g_perf_active = true;
    LOGI("Applying performance mode (active_clients=%d)", g_active_clients.load());
    for (auto& entry : g_perf_baseline) {
        if (!entry.armed) continue;
        if (entry.kind == 'P') {
            if (entry.key == "debug.adreno.gov") continue;
            setPropSafe(entry.key.c_str(), entry.applied.c_str());
            continue;
        }

        auto result = gameunlocker::selinux::safe_sysfs_write(
            entry.key.c_str(), entry.applied.c_str());
        if (entry.key == governorPath &&
            result == gameunlocker::selinux::SysfsWriteResult::DENIED) {
            LOGW("Cannot set Adreno governor (SELinux). Using props fallback.");
            for (auto& fallback : g_perf_baseline) {
                if (fallback.kind == 'P' && fallback.key == "debug.adreno.gov") {
                    fallback.armed = true;
                    if (writeBaselineState(g_perf_baseline)) {
                        setPropSafe(fallback.key.c_str(), fallback.applied.c_str());
                    } else {
                        fallback.armed = false;
                        LOGE("Adreno property fallback skipped because its baseline could not be saved");
                    }
                    break;
                }
            }
        }
    }
}

static void restorePerfModeLocked() {
    if (!g_perf_active) {
        restorePersistedBaseline();
        return;
    }
    g_perf_active = false;

    LOGI("Restoring baseline (active_clients=%d)", g_active_clients.load());
    bool restored = restoreBaselineEntries(g_perf_baseline);
    bool removed = restored &&
                   (unlink(PERF_BASELINE_PATH) == 0 || errno == ENOENT);
    if (restored && removed) {
        g_perf_baseline.clear();
    } else {
        LOGW("Performance baseline retained for recovery on next daemon start");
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
            g_whitelisted_uids.insert(target_uid);
            LOGI("Whitelisted UID: %u", (unsigned)target_uid);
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
        int active_sessions;
        {
            std::lock_guard<std::mutex> lock(g_perf_mutex);
            if (g_shutting_down) {
                close(client_fd);
                return;
            }
            if (g_active_clients.fetch_add(1) == 0) {
                applyPerfModeLocked();
            }
            active_sessions = g_active_clients.load();
        }
        LOGI("Game connected (uid=%u). Active sessions: %d",
             (unsigned)ucred.uid, active_sessions);
        char ping[16];
        while (read(client_fd, ping, sizeof(ping)) > 0) {}

        int remaining;
        {
            std::lock_guard<std::mutex> lock(g_perf_mutex);
            remaining = g_active_clients.fetch_sub(1) - 1;
            if (remaining == 0) {
                restorePerfModeLocked();
            }
        }
        LOGI("Game disconnected (uid=%u). Remaining sessions: %d",
             (unsigned)ucred.uid, remaining);
        close(client_fd);
        return;
    }
    LOGW("Unknown command from uid=%u: %s", (unsigned)ucred.uid, command.c_str());
    close(client_fd);
}

int main(int argc, char** argv) {
    if (argc == 2 && strcmp(argv[1], "--restore") == 0) {
        return restorePersistedBaseline() ? 0 : 1;
    }
    if (argc == 2 && strcmp(argv[1], "--status") == 0) {
        return daemonIsRunning() ? 0 : 1;
    }

    struct sigaction stop_action{};
    stop_action.sa_handler = handleStopSignal;
    sigemptyset(&stop_action.sa_mask);
    sigaction(SIGTERM, &stop_action, nullptr);
    sigaction(SIGINT, &stop_action, nullptr);

    LOGI("GameUnlocker daemon starting (pid=%d)", getpid());
    if (!restorePersistedBaseline()) {
        LOGW("A previous performance baseline remains pending; new tuning will be skipped");
    }

    int server_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (server_fd < 0) {
        LOGE("socket() failed: %s", strerror(errno));
        return 1;
    }
    struct sockaddr_un addr{};
    const int addr_len = daemonSocketAddress(addr);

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
    while (!g_stop_requested) {
        struct pollfd server_poll{};
        server_poll.fd = server_fd;
        server_poll.events = POLLIN;
        int ready = poll(&server_poll, 1, 1000);
        if (ready == 0) continue;
        if (ready < 0) {
            if (errno == EINTR) continue;
            LOGE("poll() error: %s", strerror(errno));
            break;
        }
        if (g_stop_requested) break;
        if (!(server_poll.revents & POLLIN)) continue;

        int client_fd = accept(server_fd, nullptr, nullptr);
        if (client_fd >= 0) {
            std::thread(handleClient, client_fd).detach();
        } else if (errno != EINTR) {
            LOGE("accept() error: %s", strerror(errno));
        }
    }
    {
        std::lock_guard<std::mutex> lock(g_perf_mutex);
        g_shutting_down = true;
        restorePerfModeLocked();
    }
    close(server_fd);
    return 0;
}
