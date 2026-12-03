#include "CpuInfoHook.hpp"
#include "logger.hpp"
#include <bytehook.h>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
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

static std::string buildCpuInfoPayload(const std::string& hardware) {
    std::string out;
    out.reserve(4096);
    out += "Processor\t: AArch64 Processor rev 0 (aarch64)\n";
    for (int i = 0; i < 8; ++i) {
        const char* part = "0xd46";
        if (i >= 3 && i <= 4) part = "0xd47";
        else if (i >= 5 && i <= 6) part = "0xd4d";
        else if (i == 7) part = "0xd4e";

        char block[512];
        snprintf(
            block, sizeof(block),
            "processor\t: %d\n"
            "BogoMIPS\t: 57.60\n"
            "Features\t: fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics fphp asimdhp cpuid asimdrdm jscvt fcma lrcpc dcpop sha3 sm3 sm4 asimddp sha512 asimdfhm dit uscat ilrcpc flagm ssbs sb paca pacg dcpodp flagm2 frintts i8mm bti bf16 flagm3 mops\n"
            "CPU implementer\t: 0x41\n"
            "CPU architecture: 8\n"
            "CPU variant\t: 0x0\n"
            "CPU part\t: %s\n"
            "CPU revision\t: 0\n\n",
            i, part);
        out += block;
    }
    out += "Hardware\t: ";
    out += hardware;
    out += "\n";
    return out;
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

bool CpuInfoHook::onEnable(const Context& /*ctx*/) {
    if (!enabled_) return false;
    g_cpuinfo_payload = buildCpuInfoPayload(hardware_);

    int ret = bytehook_init(BYTEHOOK_MODE_AUTOMATIC, false);
    if (ret != 0) {
        LOGE("CpuInfoHook: bytehook_init failed (%d)", ret);
        return false;
    }

    bytehook_hook_all(nullptr, "open", reinterpret_cast<void*>(my_open), nullptr, nullptr);
    bytehook_hook_all(nullptr, "openat", reinterpret_cast<void*>(my_openat), nullptr, nullptr);
    bytehook_hook_all(nullptr, "__open_2", reinterpret_cast<void*>(my___open_2), nullptr, nullptr);
    bytehook_hook_all(nullptr, "__openat_2", reinterpret_cast<void*>(my___openat_2), nullptr, nullptr);
    bytehook_hook_all(nullptr, "fopen", reinterpret_cast<void*>(my_fopen), nullptr, nullptr);

    LOGI("CpuInfoHook: active (hardware='%s')", hardware_.c_str());
    return true;
}

REGISTER_HOOK(CpuInfoHook);

} // namespace gameunlocker
