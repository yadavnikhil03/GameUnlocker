#include "CpuInfoHook.hpp"
#include "logger.hpp"
#include "NativeHooks.hpp"
#include <cerrno>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef MFD_CLOEXEC
#define MFD_CLOEXEC 0x0001U
#endif

#ifndef __NR_memfd_create
#if defined(__aarch64__)
#define __NR_memfd_create 279
#elif defined(__arm__)
#define __NR_memfd_create 385
#endif
#endif

#ifndef O_TMPFILE
#define O_TMPFILE (020000000 | O_DIRECTORY)
#endif

namespace gameunlocker {

bool CpuInfoHook::enabled_ = false;
std::string CpuInfoHook::hardware_ = "Qualcomm Technologies, Inc SM8650";

static std::string g_cpuinfo_payload;

void CpuInfoHook::setConfig(bool enabled, const std::string& hardware) {
    enabled_ = enabled;
    if (!hardware.empty()) {
        if (hardware == "qcom") {
            hardware_ = "Qualcomm Technologies, Inc SM8650";
        } else {
            hardware_ = hardware;
        }
    }
}

static bool buildCpuInfoPayload(const std::string& hardware, std::string& payload) {
    constexpr size_t kMaxCpuInfoBytes = 1024 * 1024;
    int fd = open("/proc/cpuinfo", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;

    std::string original;
    char chunk[4096];
    bool readOk = true;
    while (true) {
        ssize_t bytes = read(fd, chunk, sizeof(chunk));
        if (bytes < 0) {
            if (errno == EINTR) continue;
            readOk = false;
            break;
        }
        if (bytes == 0) break;
        original.append(chunk, static_cast<size_t>(bytes));
        if (original.size() > kMaxCpuInfoBytes) {
            readOk = false;
            break;
        }
    }
    close(fd);
    if (!readOk || original.empty()) return false;

    payload.clear();
    payload.reserve(original.size() + hardware.size() + 16);
    bool replacedHardware = false;
    size_t start = 0;
    while (start < original.size()) {
        size_t end = original.find('\n', start);
        bool hasNewline = end != std::string::npos;
        if (!hasNewline) end = original.size();

        std::string line = original.substr(start, end - start);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string key = line.substr(0, colon);
            size_t keyStart = 0;
            while (keyStart < key.size() &&
                   std::isspace(static_cast<unsigned char>(key[keyStart]))) {
                ++keyStart;
            }
            while (key.size() > keyStart &&
                   std::isspace(static_cast<unsigned char>(key.back()))) {
                key.pop_back();
            }
            if (key.substr(keyStart) == "Hardware") {
                line = "Hardware\t: " + hardware;
                replacedHardware = true;
            }
        }
        payload += line;
        if (hasNewline) payload += '\n';
        start = hasNewline ? end + 1 : end;
    }

    if (!replacedHardware) {
        if (!payload.empty() && payload.back() != '\n') payload += '\n';
        payload += "Hardware\t: " + hardware + "\n";
    }
    return true;
}

static int createSpoofedCpuInfoFd(bool cloexec) {
    if (g_cpuinfo_payload.empty()) return -1;
    unsigned int mfdFlags = cloexec ? MFD_CLOEXEC : 0U;
    int fd = static_cast<int>(syscall(__NR_memfd_create, "cpuinfo", mfdFlags));
    if (fd < 0) return -1;

    const char* ptr = g_cpuinfo_payload.data();
    size_t remaining = g_cpuinfo_payload.size();
    while (remaining > 0) {
        ssize_t written = write(fd, ptr, remaining);
        if (written < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        ptr += written;
        remaining -= static_cast<size_t>(written);
    }

    if (lseek(fd, 0, SEEK_SET) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int trySpoofCpuInfoFd(const char* pathname, int flags) {
    if (pathname && strcmp(pathname, "/proc/cpuinfo") == 0 && (flags & O_ACCMODE) == O_RDONLY) {
        return createSpoofedCpuInfoFd((flags & O_CLOEXEC) != 0);
    }
    return -1;
}

static int my_open(const char* pathname, int flags, ...) {
    BYTEHOOK_STACK_SCOPE();
    bool hasMode = ((flags & O_CREAT) != 0) || ((flags & O_TMPFILE) == O_TMPFILE);
    mode_t mode = 0;
    if (hasMode) {
        va_list ap;
        va_start(ap, flags);
        mode = static_cast<mode_t>(va_arg(ap, int));
        va_end(ap);
    }
    int memfd = trySpoofCpuInfoFd(pathname, flags);
    if (memfd >= 0) return memfd;
    return hasMode
        ? BYTEHOOK_CALL_PREV(my_open, pathname, flags, mode)
        : BYTEHOOK_CALL_PREV(my_open, pathname, flags);
}

static int my_openat(int dirfd, const char* pathname, int flags, ...) {
    BYTEHOOK_STACK_SCOPE();
    bool hasMode = ((flags & O_CREAT) != 0) || ((flags & O_TMPFILE) == O_TMPFILE);
    mode_t mode = 0;
    if (hasMode) {
        va_list ap;
        va_start(ap, flags);
        mode = static_cast<mode_t>(va_arg(ap, int));
        va_end(ap);
    }
    int memfd = trySpoofCpuInfoFd(pathname, flags);
    if (memfd >= 0) return memfd;
    return hasMode
        ? BYTEHOOK_CALL_PREV(my_openat, dirfd, pathname, flags, mode)
        : BYTEHOOK_CALL_PREV(my_openat, dirfd, pathname, flags);
}

static int my___open_2(const char* pathname, int flags) {
    BYTEHOOK_STACK_SCOPE();
    int memfd = trySpoofCpuInfoFd(pathname, flags);
    if (memfd >= 0) return memfd;
    return BYTEHOOK_CALL_PREV(my___open_2, pathname, flags);
}

static int my___openat_2(int dirfd, const char* pathname, int flags) {
    BYTEHOOK_STACK_SCOPE();
    int memfd = trySpoofCpuInfoFd(pathname, flags);
    if (memfd >= 0) return memfd;
    return BYTEHOOK_CALL_PREV(my___openat_2, dirfd, pathname, flags);
}

static FILE* my_fopen(const char* pathname, const char* mode) {
    BYTEHOOK_STACK_SCOPE();
    if (pathname && strcmp(pathname, "/proc/cpuinfo") == 0 &&
        mode && mode[0] == 'r' && strchr(mode, '+') == nullptr) {
        int memfd = createSpoofedCpuInfoFd(strchr(mode, 'e') != nullptr);
        if (memfd >= 0) {
            FILE* fp = fdopen(memfd, mode);
            if (fp) return fp;
            close(memfd);
        }
    }
    return BYTEHOOK_CALL_PREV(my_fopen, pathname, mode);
}

// Java reads files through these two system libraries.
static bool shouldHook(const char* path, void*) {
    if (isAppLibrary(path)) return true;
    const char* name = path ? strrchr(path, '/') : nullptr;
    return name && (strcmp(name, "/libjavacore.so") == 0 || strcmp(name, "/libopenjdk.so") == 0);
}

bool CpuInfoHook::onEnable(const Context& /*ctx*/) {
    if (!enabled_) return false;
    if (!buildCpuInfoPayload(hardware_, g_cpuinfo_payload)) {
        LOGE("CpuInfoHook: failed to read original /proc/cpuinfo; spoofing disabled");
        return false;
    }

    int ret = initNativeHooks();
    if (ret != 0) {
        LOGE("CpuInfoHook: ByteHook init failed (%d)", ret);
        return false;
    }

    // The names with 64 are the same functions, each library imports one or the other.
    const struct {
        const char* symbol;
        void* proxy;
    } hooks[] = {
        {"open", reinterpret_cast<void*>(my_open)},
        {"open64", reinterpret_cast<void*>(my_open)},
        {"openat", reinterpret_cast<void*>(my_openat)},
        {"openat64", reinterpret_cast<void*>(my_openat)},
        {"__open_2", reinterpret_cast<void*>(my___open_2)},
        {"__openat_2", reinterpret_cast<void*>(my___openat_2)},
        {"fopen", reinterpret_cast<void*>(my_fopen)},
        {"fopen64", reinterpret_cast<void*>(my_fopen)},
    };
    for (const auto& hook : hooks) {
        bytehook_hook_partial(shouldHook, nullptr, nullptr, hook.symbol, hook.proxy, nullptr, nullptr);
    }

    LOGI("CpuInfoHook: active (hardware='%s')", hardware_.c_str());
    return true;
}

REGISTER_HOOK(CpuInfoHook);

} // namespace gameunlocker
