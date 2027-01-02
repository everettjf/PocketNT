#include "ntsync.hpp"

#ifdef __linux__

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstdlib>

#include "../log.hpp"

namespace pn::ntsync {

namespace {

// Exact UAPI definitions from mainline Linux include/uapi/linux/ntsync.h (6.14+).
struct ntsync_sem_args {
    u32 count;
    u32 max;
};

struct ntsync_mutex_args {
    u32 owner;
    u32 count;
};

struct ntsync_event_args {
    u32 manual;
    u32 signaled;
};

struct ntsync_wait_args {
    u64 timeout;
    u64 objs;
    u32 count;
    u32 index;
    u32 flags;
    u32 owner;
    u32 alert;
    u32 pad;
};

constexpr unsigned long kCreateSem   = _IOW ('N', 0x80, ntsync_sem_args);
constexpr unsigned long kSemRelease  = _IOWR('N', 0x81, u32);
constexpr unsigned long kWaitAny     = _IOWR('N', 0x82, ntsync_wait_args);
constexpr unsigned long kWaitAll     = _IOWR('N', 0x83, ntsync_wait_args);
constexpr unsigned long kCreateMutex = _IOW ('N', 0x84, ntsync_mutex_args);
constexpr unsigned long kMutexUnlock = _IOWR('N', 0x85, ntsync_mutex_args);
constexpr unsigned long kMutexKill   = _IOW ('N', 0x86, u32);
constexpr unsigned long kCreateEvent = _IOW ('N', 0x87, ntsync_event_args);
constexpr unsigned long kEventSet    = _IOR ('N', 0x88, u32);
constexpr unsigned long kEventReset  = _IOR ('N', 0x89, u32);
constexpr unsigned long kEventPulse  = _IOR ('N', 0x8a, u32);
constexpr unsigned long kSemRead     = _IOR ('N', 0x8b, ntsync_sem_args);
constexpr unsigned long kMutexRead   = _IOR ('N', 0x8c, ntsync_mutex_args);
constexpr unsigned long kEventRead   = _IOR ('N', 0x8d, ntsync_event_args);

int relocate_fd(int fd) {
    if (fd < 0) return -1;
    // Stay strictly above PocketNT's reserved session fds (win32k/session.hpp: 180..186).
    int moved = ::fcntl(fd, F_DUPFD_CLOEXEC, 256);
    ::close(fd);
    return moved;
}

int open_dev() {
    const char* off = std::getenv("POCKETNT_NO_NTSYNC");
    if (off && *off && *off != '0') return -1;
    int fd = ::open("/dev/ntsync", O_RDWR | O_CLOEXEC);
    if (fd < 0) fd = ::open("/dev/ntsync", O_RDONLY | O_CLOEXEC);
    fd = relocate_fd(fd);
    if (fd >= 0) {
        PN_INFO("[sync] /dev/ntsync enabled (fd %d)", fd);
    }
    return fd;
}

}  // namespace

int dev_fd() {
    static int fd = open_dev();
    return fd;
}

int create_event(bool manual, bool signaled) {
    int d = dev_fd();
    if (d < 0) return -1;
    ntsync_event_args a{manual ? 1u : 0u, signaled ? 1u : 0u};
    return relocate_fd(::ioctl(d, kCreateEvent, &a));
}

int create_semaphore(u32 count, u32 max) {
    int d = dev_fd();
    if (d < 0) return -1;
    ntsync_sem_args a{count, max};
    return relocate_fd(::ioctl(d, kCreateSem, &a));
}

int create_mutex(u32 owner_tid, u32 count) {
    int d = dev_fd();
    if (d < 0) return -1;
    ntsync_mutex_args a{owner_tid, count};
    return relocate_fd(::ioctl(d, kCreateMutex, &a));
}

bool event_set(int fd, u32* prev) {
    u32 p = 0;
    if (::ioctl(fd, kEventSet, &p) < 0) return false;
    if (prev) *prev = p;
    return true;
}

bool event_reset(int fd, u32* prev) {
    u32 p = 0;
    if (::ioctl(fd, kEventReset, &p) < 0) return false;
    if (prev) *prev = p;
    return true;
}

bool event_pulse(int fd, u32* prev) {
    u32 p = 0;
    if (::ioctl(fd, kEventPulse, &p) < 0) return false;
    if (prev) *prev = p;
    return true;
}

bool event_read(int fd, bool* manual, bool* signaled) {
    ntsync_event_args a{};
    if (::ioctl(fd, kEventRead, &a) < 0) return false;
    if (manual) *manual = a.manual != 0;
    if (signaled) *signaled = a.signaled != 0;
    return true;
}

bool sem_release(int fd, u32 add, i32* prev) {
    u32 v = add;
    if (::ioctl(fd, kSemRelease, &v) < 0) return false;
    if (prev) *prev = static_cast<i32>(v);
    return true;
}

bool sem_read(int fd, i32* count, i32* max) {
    ntsync_sem_args a{};
    if (::ioctl(fd, kSemRead, &a) < 0) return false;
    if (count) *count = static_cast<i32>(a.count);
    if (max) *max = static_cast<i32>(a.max);
    return true;
}

bool mutex_unlock(int fd, u32 owner_tid, i32* prev_depth) {
    ntsync_mutex_args a{owner_tid, 0};
    if (::ioctl(fd, kMutexUnlock, &a) < 0) return false;
    if (prev_depth) *prev_depth = 1 - static_cast<i32>(a.count);
    return true;
}

bool mutex_kill(int fd, u32 owner_tid) {
    u32 t = owner_tid;
    return ::ioctl(fd, kMutexKill, &t) == 0;
}

bool mutex_read(int fd, u32* owner_tid, u32* count, bool* abandoned) {
    ntsync_mutex_args a{};
    int r = ::ioctl(fd, kMutexRead, &a);
    if (r < 0 && errno != EOWNERDEAD) return false;
    if (abandoned) *abandoned = (r < 0 && errno == EOWNERDEAD);
    if (owner_tid) *owner_tid = a.owner;
    if (count) *count = a.count;
    return true;
}

int wait(const u32* fds, u32 count, bool all, u32 owner_tid, u64 timeout_ns, u32 alert_fd, u32& out_index) {
    int d = dev_fd();
    if (d < 0) return -1;
    ntsync_wait_args a{};
    a.timeout = timeout_ns;
    a.objs = reinterpret_cast<u64>(fds);
    a.count = count;
    a.index = 0;
    a.flags = 0;  // CLOCK_MONOTONIC
    a.owner = owner_tid ? owner_tid : 1u;  // Linux ntsync rejects owner == 0 with EINVAL
    a.alert = alert_fd;
    a.pad = 0;
    if (::ioctl(d, all ? kWaitAll : kWaitAny, &a) == 0) {
        out_index = a.index;
        return 0;
    }
    if (errno == EOWNERDEAD) {
        out_index = a.index;
        return 1;
    }
    if (errno == ETIMEDOUT) return 2;
    if (errno == EINTR) return 3;
    return -1;
}

int try_acquire(int fd, u32 owner_tid) {
    u32 f = static_cast<u32>(fd);
    u32 idx = 0;
    int r = wait(&f, 1, false, owner_tid, 0, 0, idx);
    return (r == 0 || r == 1) ? r : 2;
}

}  // namespace pn::ntsync

#else

namespace pn::ntsync {

int dev_fd() { return -1; }
int create_event(bool, bool) { return -1; }
int create_semaphore(u32, u32) { return -1; }
int create_mutex(u32, u32) { return -1; }
bool event_set(int, u32*) { return false; }
bool event_reset(int, u32*) { return false; }
bool event_pulse(int, u32*) { return false; }
bool event_read(int, bool*, bool*) { return false; }
bool sem_release(int, u32, i32*) { return false; }
bool sem_read(int, i32*, i32*) { return false; }
bool mutex_unlock(int, u32, i32*) { return false; }
bool mutex_kill(int, u32) { return false; }
bool mutex_read(int, u32*, u32*, bool*) { return false; }
int wait(const u32*, u32, bool, u32, u64, u32, u32&) { return -1; }
int try_acquire(int, u32) { return 2; }

}  // namespace pn::ntsync

#endif
