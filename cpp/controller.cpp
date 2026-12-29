#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <cstring>
#include <cerrno>
#include <cstdlib>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <poll.h>
#include <signal.h>
#include <android/log.h>
#include <fcntl.h>
#include <csignal>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <ctime>
#include <dirent.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <unordered_set>
#include <utility>
#include "DaemonSocket.hpp"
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

#ifndef __NR_pidfd_open
#define __NR_pidfd_open 434
#endif

static constexpr int kSessionPollMs = 3000;
// Foreground is 0, visible 100 and perceptible 200; the previous app gets 700.
static constexpr int kMaxActiveOomScore = 200;

static int                g_active_sessions = 0;
static std::mutex         g_perf_mutex;
static bool               g_perf_active = false;
static bool               g_shutting_down = false;
static volatile std::sig_atomic_t g_stop_requested = 0;

enum class Limit { None, AtLeast, AtMost };

struct PerfBaselineEntry {
    std::string key;
    std::string saved;
    std::string applied;
    Limit limit = Limit::None;
};

static std::vector<PerfBaselineEntry> g_perf_baseline;
static constexpr const char* PERF_BASELINE_PATH = "/data/adb/gameunlocker/perf_baseline";
static constexpr size_t kMaxPerfEntries = 64;

static void handleStopSignal(int) {
    g_stop_requested = 1;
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

// Everything performance mode may change. Nothing else is ever written, or restored from disk.
static bool isAllowedBaselineTarget(const std::string& key) {
    static const char* const kNodes[] = {
        // Adreno
        "/sys/class/kgsl/kgsl-3d0/devfreq/governor",
        "/sys/class/kgsl/kgsl-3d0/devfreq/min_freq",
        "/sys/class/kgsl/kgsl-3d0/min_pwrlevel",
        "/sys/class/kgsl/kgsl-3d0/idle_timer",
        "/sys/kernel/gpu/gpu0/devfreq/governor",
        "/sys/kernel/gpu/gpu0/devfreq/min_freq",
        "/sys/kernel/gpu/gpu0/min_pwrlevel",
        "/sys/kernel/gpu/gpu0/idle_timer",
        // MediaTek, Exynos, Tensor, and other Mali or PowerVR chips
        "/sys/kernel/ged/hal/custom_boost_gpu_freq",
        "/sys/kernel/gpu/gpu_min_clock",
        "/sys/devices/platform/*.mali/scaling_min_freq",
        "/sys/class/devfreq/*/min_freq",
        // CPU
        "/sys/devices/system/cpu/cpufreq/*/up_rate_limit_us",
        "/sys/devices/system/cpu/cpufreq/*/down_rate_limit_us",
        "/sys/devices/system/cpu/cpufreq/*/*/up_rate_limit_us",
        "/sys/devices/system/cpu/cpufreq/*/*/down_rate_limit_us",
        "/sys/devices/system/cpu/cpufreq/*/rate_limit_us",
        "/sys/devices/system/cpu/cpufreq/*/*/rate_limit_us",
        "/sys/devices/system/cpu/cpufreq/*/min_sample_time",
        "/sys/devices/system/cpu/cpufreq/*/*/min_sample_time",
        "/sys/devices/system/cpu/cpu*/cpufreq/*/min_sample_time",
        // Only older versions changed this one. Their saved value can still be restored.
        "/proc/sys/vm/swappiness",
    };
    for (const char* node : kNodes) {
        if (fnmatch(node, key.c_str(), FNM_PATHNAME | FNM_PERIOD) == 0) return true;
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

    std::string contents = "GU_PERF_BASELINE_V2\t" + encodeHex(bootId) + "\n";
    for (const auto& entry : entries) {
        if (!isAllowedBaselineTarget(entry.key)) return false;
        contents += entry.key;
        contents.push_back('\t');
        contents += encodeHex(entry.saved);
        contents.push_back('\t');
        contents += encodeHex(entry.applied);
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

static bool parseBaselineBootId(const std::string& contents, std::string& bootId) {
    size_t newline = contents.find('\n');
    if (newline == std::string::npos) return false;
    std::vector<std::string> header = splitFields(contents.substr(0, newline));
    return header.size() == 2 && header[0].rfind("GU_PERF_BASELINE_", 0) == 0 &&
           decodeHex(header[1], bootId) && !bootId.empty();
}

static bool parseBaselineEntries(const std::string& contents, std::vector<PerfBaselineEntry>& entries) {
    entries.clear();
    std::unordered_set<std::string> seen;
    size_t start = contents.find('\n') + 1;
    while (start < contents.size()) {
        size_t end = contents.find('\n', start);
        if (end == std::string::npos) end = contents.size();
        std::vector<std::string> fields = splitFields(contents.substr(start, end - start));
        if (fields.size() != 3) return false;

        PerfBaselineEntry entry;
        entry.key = fields[0];
        if (!isAllowedBaselineTarget(entry.key) ||
            !decodeHex(fields[1], entry.saved) ||
            !decodeHex(fields[2], entry.applied) ||
            entry.saved.size() > 1024 || entry.applied.size() > 1024 ||
            !seen.insert(entry.key).second) {
            return false;
        }
        entries.push_back(std::move(entry));
        if (entries.size() > kMaxPerfEntries) return false;
        start = end + 1;
    }
    return true;
}

static bool restoreBaselineEntries(const std::vector<PerfBaselineEntry>& entries) {
    bool complete = true;
    for (const auto& entry : entries) {
        if (entry.saved == entry.applied) continue;

        char current[2048] = {0};
        if (!gameunlocker::selinux::safe_sysfs_read(entry.key.c_str(), current, sizeof(current))) {
            if (access(entry.key.c_str(), F_OK) == 0) {
                LOGW("Cannot read performance value during restore: %s", entry.key.c_str());
                complete = false;
            }
            continue;
        }

        if (current == entry.saved) continue;
        if (current != entry.applied) {
            LOGI("Preserving externally changed performance value: %s", entry.key.c_str());
            continue;
        }

        auto result = gameunlocker::selinux::safe_sysfs_write(entry.key.c_str(), entry.saved.c_str());
        if (result != gameunlocker::selinux::SysfsWriteResult::OK &&
            result != gameunlocker::selinux::SysfsWriteResult::SKIPPED) {
            LOGW("Cannot restore performance value: %s", entry.key.c_str());
            complete = false;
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
    if (!parseBaselineBootId(contents, savedBootId)) {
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
    std::vector<PerfBaselineEntry> entries;
    if (!parseBaselineEntries(contents, entries)) {
        LOGE("Persisted performance baseline is invalid; refusing unsafe restore");
        return false;
    }
    if (!restoreBaselineEntries(entries)) return false;
    if (unlink(PERF_BASELINE_PATH) != 0 && errno != ENOENT) {
        LOGE("Could not remove restored performance baseline: %s", strerror(errno));
        return false;
    }
    return true;
}

static bool daemonIsRunning() {
    int fd = gameunlocker::connectDaemon();
    if (fd < 0) return false;
    close(fd);
    return true;
}

static std::string readNode(const std::string& path) {
    char value[1024] = {0};
    gameunlocker::selinux::safe_sysfs_read(path.c_str(), value, sizeof(value));
    return value;
}

static std::vector<std::string> listDirectory(const std::string& path) {
    std::vector<std::string> names;
    DIR* dir = opendir(path.c_str());
    if (!dir) return names;
    while (const dirent* entry = readdir(dir)) {
        if (entry->d_name[0] != '.') names.emplace_back(entry->d_name);
    }
    closedir(dir);
    return names;
}

static bool satisfies(Limit limit, long current, long wanted) {
    return limit == Limit::AtLeast ? current >= wanted : current <= wanted;
}

static bool planChange(const std::string& path, const std::string& value, Limit limit = Limit::None) {
    const std::string current = readNode(path);
    if (current.empty() || g_perf_baseline.size() >= kMaxPerfEntries) return false;
    g_perf_baseline.push_back({path, current, value, limit});
    return true;
}

// Changes a number only if that makes the phone react faster than it already does.
static bool planLimit(const std::string& path, Limit limit, long wanted) {
    const std::string current = readNode(path);
    if (current.empty()) return false;
    if (satisfies(limit, std::atol(current.c_str()), wanted)) return true;
    return planChange(path, std::to_string(wanted), limit);
}

// Raises the lowest GPU speed to about half of the top one. The GPU no longer has to climb from
// idle in the middle of a frame, and unlike a locked top speed it can still slow down and cool off.
static bool planGpuFloor(const std::string& minNode, const std::string& maxNode, const std::string& tableNode) {
    const long top = std::atol(readNode(maxNode).c_str());
    const std::string table = readNode(tableNode);
    long floor = 0;
    for (const char* pos = table.c_str(); *pos;) {
        char* end = nullptr;
        const long speed = std::strtol(pos, &end, 10);
        if (end == pos) {
            ++pos;
            continue;
        }
        pos = end;
        if (speed >= top / 2 && speed <= top && (floor == 0 || speed < floor)) floor = speed;
    }
    return top > 0 && floor > 0 && planLimit(minNode, Limit::AtLeast, floor);
}

static const char* planGpu() {
    for (const std::string root : {"/sys/class/kgsl/kgsl-3d0", "/sys/kernel/gpu/gpu0"}) {
        const std::string devfreq = root + "/devfreq/";
        const bool governor = planChange(devfreq + "governor", "performance");
        bool floor = planGpuFloor(devfreq + "min_freq", devfreq + "max_freq", devfreq + "available_frequencies");
        if (!floor) {
            const long levels = std::atol(readNode(root + "/num_pwrlevels").c_str());
            floor = levels > 1 && planLimit(root + "/min_pwrlevel", Limit::AtMost, (levels - 1) / 2);
        }
        const bool idle = planLimit(root + "/idle_timer", Limit::AtLeast, 80);
        if (governor || floor || idle) return "Adreno";
    }

    // MediaTek counts speed steps from the top, 0 is the fastest.
    const std::string ged = "/sys/kernel/ged/hal/";
    const long steps = std::atol(readNode(ged + "total_gpu_freq_level_count").c_str());
    if (steps > 1 && planLimit(ged + "custom_boost_gpu_freq", Limit::AtMost, (steps - 1) / 2)) return "MediaTek";

    const std::string exynos = "/sys/kernel/gpu/";
    if (planGpuFloor(exynos + "gpu_min_clock", exynos + "gpu_max_clock", exynos + "gpu_freq_table")) return "Exynos";

    for (const std::string& device : listDirectory("/sys/devices/platform")) {
        if (fnmatch("*.mali", device.c_str(), 0) != 0) continue;
        const std::string mali = "/sys/devices/platform/" + device + "/";
        if (planGpuFloor(mali + "scaling_min_freq", mali + "scaling_max_freq", mali + "available_frequencies")) {
            return "Tensor";
        }
    }

    // Unisoc and others. The same folder also has memory buses, which stay as they are.
    for (const std::string& device : listDirectory("/sys/class/devfreq")) {
        if (device != "gpufreq" && fnmatch("*.gpu", device.c_str(), 0) != 0 &&
            fnmatch("*.gpu[0-9]", device.c_str(), 0) != 0 && fnmatch("*.mali", device.c_str(), 0) != 0) {
            continue;
        }
        const std::string gpu = "/sys/class/devfreq/" + device + "/";
        if (planGpuFloor(gpu + "min_freq", gpu + "max_freq", gpu + "available_frequencies")) return "devfreq";
    }
    return nullptr;
}

// Lets the CPU speed up sooner and hold its speed between frames. The settings are in a folder
// named after the governor (schedutil, walt, sugov_ext, ...), one per cluster or one for all.
static bool planCpu() {
    const std::string root = "/sys/devices/system/cpu/cpufreq/";
    bool found = false;
    for (const std::string& entry : listDirectory(root)) {
        std::string folder = root + entry;
        if (entry.rfind("policy", 0) == 0) folder += "/" + readNode(folder + "/scaling_governor");
        found |= planLimit(folder + "/up_rate_limit_us", Limit::AtMost, 500);
        found |= planLimit(folder + "/down_rate_limit_us", Limit::AtLeast, 20000);
        // Kernels without the two limits above use one for both directions. 2 ms is the
        // highest default of current kernels, older ones wait up to 10 ms.
        found |= planLimit(folder + "/rate_limit_us", Limit::AtMost, 2000);
        // The "interactive" governor of older phones.
        found |= planLimit(folder + "/min_sample_time", Limit::AtLeast, 40000);
    }
    if (found) return true;

    // Kernels before 4.4 have no policy folders and may keep the governor's settings per CPU.
    for (const std::string& cpu : listDirectory("/sys/devices/system/cpu")) {
        if (fnmatch("cpu[0-9]*", cpu.c_str(), 0) != 0) continue;
        found |= planLimit("/sys/devices/system/cpu/" + cpu + "/cpufreq/interactive/min_sample_time",
                           Limit::AtLeast, 40000);
    }
    return found;
}

static void applyPerfModeLocked() {
    if (g_perf_active) return;
    if (!restorePersistedBaseline()) {
        LOGW("Skipping performance mode because an earlier baseline could not be restored");
        return;
    }

    g_perf_baseline.clear();
    const char* gpu = planGpu();
    const bool cpu = planCpu();
    LOGI("Performance controls: GPU %s, CPU %s", gpu ? gpu : "none", cpu ? "found" : "none");

    if (g_perf_baseline.empty()) return;
    if (!writeBaselineState(g_perf_baseline)) {
        g_perf_baseline.clear();
        LOGE("Performance tuning skipped because its baseline could not be saved");
        return;
    }

    g_perf_active = true;
    LOGI("Applying performance mode");
    bool adjusted = false;
    for (auto& entry : g_perf_baseline) {
        gameunlocker::selinux::safe_sysfs_write(entry.key.c_str(), entry.applied.c_str());
        // Drivers may clamp the value. Remember what stuck, restore compares against it.
        char actual[128] = {0};
        if (gameunlocker::selinux::safe_sysfs_read(entry.key.c_str(), actual, sizeof(actual)) &&
            entry.applied != actual) {
            entry.applied = actual;
            adjusted = true;
        }
        LOGI("%s: %s -> %s", entry.key.c_str(), entry.saved.c_str(), entry.applied.c_str());
    }
    if (adjusted && !writeBaselineState(g_perf_baseline)) {
        LOGW("Could not update the saved performance baseline");
    }
}

// Vendor services reset these limits after their own short boosts, so put them back. Some do it
// every few seconds, so this is not logged. It would push everything else out of the saved log.
static void holdLimits() {
    std::lock_guard<std::mutex> lock(g_perf_mutex);
    if (!g_perf_active) return;
    for (const auto& entry : g_perf_baseline) {
        if (entry.limit == Limit::None) continue;
        const std::string current = readNode(entry.key);
        if (!current.empty() &&
            !satisfies(entry.limit, std::atol(current.c_str()), std::atol(entry.applied.c_str()))) {
            gameunlocker::selinux::safe_sysfs_write(entry.key.c_str(), entry.applied.c_str());
        }
    }
}

static void restorePerfModeLocked() {
    if (!g_perf_active) {
        restorePersistedBaseline();
        return;
    }
    g_perf_active = false;

    LOGI("Restoring baseline");
    bool restored = restoreBaselineEntries(g_perf_baseline);
    bool removed = restored &&
                   (unlink(PERF_BASELINE_PATH) == 0 || errno == ENOENT);
    if (restored && removed) {
        g_perf_baseline.clear();
    } else {
        LOGW("Performance baseline retained for recovery on next daemon start");
    }
}

static bool parseNumber(const char* text, char terminator, long& value, const char** rest = nullptr) {
    if (!std::isdigit(static_cast<unsigned char>(*text))) return false;
    char* end = nullptr;
    errno = 0;
    value = std::strtol(text, &end, 10);
    if (errno != 0 || *end != terminator) return false;
    if (rest) *rest = end + 1;
    return true;
}

static bool readProcFile(pid_t pid, const char* name, std::string& out) {
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/%s", pid, name);
    return readSmallFile(path, out, 4096);
}

// Field 22 of /proc/<pid>/stat, tells a reused pid apart on kernels without pidfd.
static std::string processStartTime(pid_t pid) {
    std::string stat;
    if (!readProcFile(pid, "stat", stat)) return {};
    size_t pos = stat.rfind(')');
    for (int field = 2; field < 22 && pos != std::string::npos; ++field) {
        pos = stat.find(' ', pos + 1);
    }
    if (pos == std::string::npos) return {};
    return stat.substr(pos + 1, stat.find(' ', pos + 1) - pos - 1);
}

static bool isInUse(pid_t pid) {
    std::string score;
    return readProcFile(pid, "oom_score_adj", score) && std::atoi(score.c_str()) <= kMaxActiveOomScore;
}

static void setSessionActive(uid_t uid, bool active) {
    std::lock_guard<std::mutex> lock(g_perf_mutex);
    if (g_shutting_down) return;
    if (active) {
        if (g_active_sessions++ == 0) applyPerfModeLocked();
    } else {
        if (--g_active_sessions == 0) restorePerfModeLocked();
    }
    LOGI("uid %u %s, active sessions: %d", static_cast<unsigned>(uid),
         active ? "in use" : "idle", g_active_sessions);
}

// Follows a game until it exits and keeps the tuning on only while it is in use.
static void trackSession(uid_t uid, pid_t pid) {
    const std::string startTime = processStartTime(pid);
    if (startTime.empty()) return;

    const int pidFd = static_cast<int>(syscall(__NR_pidfd_open, pid, 0));
    bool active = false;
    bool wasInUse = false;
    while (true) {
        const bool inUse = isInUse(pid);
        // Phones boost everything for a moment while an app opens. Waiting one
        // round keeps that boost from being saved as the normal value.
        const bool wanted = inUse && (active || wasInUse);
        wasInUse = inUse;
        if (wanted != active) {
            active = wanted;
            setSessionActive(uid, active);
        } else if (active) {
            holdLimits();
        }

        // poll() ignores a negative fd, which leaves a plain timeout.
        struct pollfd exitPoll{pidFd, POLLIN, 0};
        const int ready = poll(&exitPoll, 1, kSessionPollMs);
        if (ready > 0 || (ready < 0 && errno != EINTR)) break;
        if (pidFd < 0 && processStartTime(pid) != startTime) break;
    }
    if (active) setSessionActive(uid, false);
    if (pidFd >= 0) close(pidFd);
}

static void handleClient(int client_fd) {
    struct ucred peer{};
    socklen_t peerLen = sizeof(peer);
    char command[64] = {0};
    // Only the root companion talks to the daemon, apps have no business here.
    const bool trusted = getsockopt(client_fd, SOL_SOCKET, SO_PEERCRED, &peer, &peerLen) == 0 && peer.uid == 0;
    const ssize_t bytes = trusted ? read(client_fd, command, sizeof(command) - 1) : 0;
    close(client_fd);
    if (!trusted) {
        LOGW("Rejected connection from uid %u", static_cast<unsigned>(peer.uid));
        return;
    }
    if (bytes <= 0) return;

    constexpr char kPrefix[] = "SESSION:";
    const char* args = command + sizeof(kPrefix) - 1;
    long uid = 0;
    long pid = 0;
    if (strncmp(command, kPrefix, sizeof(kPrefix) - 1) != 0 ||
        !parseNumber(args, ':', uid, &args) || !parseNumber(args, '\0', pid) ||
        uid < 10000 || uid > INT32_MAX || pid <= 1 || pid > INT32_MAX) {
        LOGW("Ignored malformed command");
        return;
    }
    trackSession(static_cast<uid_t>(uid), static_cast<pid_t>(pid));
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
    signal(SIGPIPE, SIG_IGN);

    // Stop signals are only delivered inside ppoll(), so none can be missed.
    sigset_t stop_signals;
    sigset_t previous_mask;
    sigemptyset(&stop_signals);
    sigaddset(&stop_signals, SIGTERM);
    sigaddset(&stop_signals, SIGINT);
    sigprocmask(SIG_BLOCK, &stop_signals, &previous_mask);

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
    const socklen_t addr_len = gameunlocker::daemonAddress(addr);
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
    LOGI("Listening on abstract socket: %s", gameunlocker::kDaemonSocketName);
    while (!g_stop_requested) {
        struct pollfd server_poll{};
        server_poll.fd = server_fd;
        server_poll.events = POLLIN;
        int ready = ppoll(&server_poll, 1, nullptr, &previous_mask);
        if (ready < 0) {
            if (errno == EINTR) continue;
            LOGE("ppoll() error: %s", strerror(errno));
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
