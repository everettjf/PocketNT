// Between the GPU driver in a Windows process (driver/umd) and the process that has Vulkan
// (driver/gpu): starts that one, maps the memory they share, and lets them wait for each other.
#include "gpu.hpp"

#include <fcntl.h>
#include <linux/futex.h>
#include <linux/memfd.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

#include <linux/vm_sockets.h>  // needs sys/socket.h

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <vector>

#include "../boot.hpp"
#include "../hostinfo.hpp"
#include "../log.hpp"
#include "../spawn.hpp"
#include "../vm.hpp"
#include "dxgk.hpp"
#include "gpu_progress.hpp"
#include "win32k.hpp"
#include "window.hpp"

namespace pn::win32k {

using namespace ::gpu;

namespace {

std::mutex g_mu;
int g_sock = -1;
Header* g_header = nullptr;
u64 g_ring_at = 0;

// The ring is published once, after its socket is ready. WARP can query it concurrently.
bool connected() { return __atomic_load_n(&g_header, __ATOMIC_ACQUIRE) != nullptr; }
bool lost() { return __atomic_load_n(&g_header->lost, __ATOMIC_ACQUIRE); }

NTSTATUS disconnect(const char* why) {
    if (!__atomic_exchange_n(&g_header->lost, 1, __ATOMIC_ACQ_REL)) {
        // There are no request IDs. Never use a late reply for another arena.
        // Keep the descriptor number reserved while other threads poll it.
        shutdown(g_sock, SHUT_RDWR);
        syscall(SYS_futex, &g_header->completed, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0);
        logf("[gpu] %s", why);
    }
    return st::UNSUCCESSFUL;
}

// Where the Vulkan process is outside of the machine that this Linux is in: the folder whose files are memory of both.
const char* remote() {
    static const char* const folder = std::getenv("POCKETNT_GPU_HOST");
    return folder;
}

bool tell(int fd, u32 what, u32 kind, u64 size, const char* file) {
    Remote r{what, kind, size, {}};
    std::snprintf(r.file, sizeof r.file, "%s", file);
    ssize_t sent;
    do sent = send(fd, &r, sizeof r, MSG_NOSIGNAL);
    while (sent < 0 && errno == EINTR);
    return sent == sizeof r;  // a short message leaves the stream unusable
}

int remote_socket() {
    sockaddr_vm a{};
    a.svm_family = AF_VSOCK, a.svm_cid = 2, a.svm_port = 7002;  // PNT_GPU_PORT of macos/protocol.h
    const int fd = socket(AF_VSOCK, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const timeval timeout{5, 0};
    if (fd >= 0 && setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout) == 0 &&
        ::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) return fd;
    logf("[gpu] nobody outside: %s", strerror(errno));
    if (fd >= 0) ::close(fd);
    return -1;
}

int remote_file(u64 size, char (&name)[48]) {
    static std::atomic<u32> count;
    std::snprintf(name, sizeof name, "gpu.%d.%u", getpid(), count++);
    char path[256];
    std::snprintf(path, sizeof path, "%s/%s", remote(), name);
    int fd = ::open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    // The machine maps such files 2 MB at a time.
    if (fd >= 0 && ftruncate(fd, static_cast<off_t>((size + 0x1FFFFF) & ~u64(0x1FFFFF))) != 0) ::close(fd), fd = -1;
    return fd;
}

// The same as below without a futex, which reaches nobody outside: one of those who wait listens to the stream.
bool remote_wait(volatile u32* word, u32 seen, u32 ms) {
    static std::mutex listening;
    auto changed = [&] { return __atomic_load_n(word, __ATOMIC_ACQUIRE) != seen || lost(); };
    for (int i = 0; i < 1000; ++i) {
        if (changed()) return true;
#ifdef __aarch64__
        asm volatile("yield");
#endif
    }
    auto now = [] {
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return t.tv_sec * 1000 + t.tv_nsec / 1000000;
    };
    const i64 until = now() + ms;
    while (!changed()) {
        const i64 left = until - now();
        if (left <= 0) return changed();
        if (listening.try_lock()) {
            pollfd p{g_sock, POLLIN, 0};
            char all[256];
            if (!changed() && poll(&p, 1, static_cast<int>(std::min<i64>(left, INT_MAX))) > 0) {
                const ssize_t n = recv(g_sock, all, sizeof all, MSG_DONTWAIT);
                if (!n || (n < 0 && errno != EAGAIN && errno != EINTR)) disconnect("the remote GPU process has ended");
            }
            listening.unlock();
            syscall(SYS_futex, word, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0);
        } else {
            timespec soon{0, 500000};
            syscall(SYS_futex, word, FUTEX_WAIT, seen, &soon, nullptr, 0);
        }
    }
    return true;
}

// Waits while *word is `seen`, for some milliseconds. False when the time is up.
bool wait_word(volatile u32* word, u32 seen, u32 ms) {
    if (remote()) return remote_wait(word, seen, ms);
    timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += ms / 1000;
    until.tv_nsec += long(ms % 1000) * 1000000;
    if (until.tv_nsec >= 1000000000) until.tv_nsec -= 1000000000, ++until.tv_sec;
    while (__atomic_load_n(word, __ATOMIC_ACQUIRE) == seen && !lost()) {
        long r = syscall(SYS_futex, word, FUTEX_WAIT_BITSET, seen, &until, nullptr, FUTEX_BITSET_MATCH_ANY);
        if (r < 0 && errno == ETIMEDOUT) return __atomic_load_n(word, __ATOMIC_ACQUIRE) != seen || lost();
    }
    return true;
}

NTSTATUS connect(Escape& e) {
    std::lock_guard lk(g_mu);
    if (!g_header) {
        char name[48];
        int mem = remote() ? remote_file(kHeader + kRingSize, name) : static_cast<int>(syscall(SYS_memfd_create, "pntgpu", MFD_CLOEXEC));
        if (mem < 0) return st::NO_MEMORY;
        if (!remote() && ftruncate(mem, kHeader + kRingSize) != 0) {
            ::close(mem);
            return st::NO_MEMORY;
        }
        u64 base = 0;
        NTSTATUS s = AddressSpace::get().map_view(base, kHeader + kRingSize, MEM_MAPPED, PAGE_READWRITE, mem, 0, true, nullptr);
        if (!nt_success(s)) {
            ::close(mem);
            return s;
        }
        if (remote()) {
            ::close(mem);
            const int fd = remote_socket();
            if (fd < 0 || !tell(fd, Remote::Ring, 0, 0, name)) {
                if (fd >= 0) ::close(fd);
                AddressSpace::get().unmap_view(base);
                return st::UNSUCCESSFUL;
            }
            g_sock = fd;
        } else {
            int sv[2];
            if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) != 0) {
                ::close(mem);
                AddressSpace::get().unmap_view(base);
                return st::INSUFFICIENT_RESOURCES;
            }
            int pid = fcntl(sv[0], F_SETFL, O_NONBLOCK) == 0 ? spawn_gpu({sv[1], mem, log_fd()}) : -1;
            ::close(sv[1]);
            ::close(mem);
            if (pid < 0) {
                ::close(sv[0]);
                AddressSpace::get().unmap_view(base);
                return st::UNSUCCESSFUL;
            }
            PN_INFO("[gpu] started, process %d", pid);
            g_sock = sv[0];
        }
        g_ring_at = base;
        __atomic_store_n(&g_header, reinterpret_cast<Header*>(base), __ATOMIC_RELEASE);
        gpu_stats_add_memory(current_pid(), 0, kHeader + kRingSize, kHeader + kRingSize);
    }
    if (!wait_word(&g_header->ready, 0, 5000) || lost()) {
        logf(lost() ? "[gpu] the Vulkan process has ended: see above" : "[gpu] the Vulkan process does not answer");
        return st::UNSUCCESSFUL;
    }
    e.b = 1;  // Escape::Wait wakes a sleeping GPU process
    e.p = g_ring_at;
    return st::SUCCESS;
}

// One outstanding request under g_mu. Never wait indefinitely inside a driver
// allocation, even when the Vulkan process is still alive.
bool socket_ready(short events, std::chrono::steady_clock::time_point deadline) {
    pollfd p{g_sock, events, 0};
    while (!lost()) {
        const auto left = deadline - std::chrono::steady_clock::now();
        if (left <= decltype(left)::zero()) return false;
        const int r = poll(&p, 1, int(std::chrono::ceil<std::chrono::milliseconds>(left).count()));
        if (r < 0 && errno == EINTR) continue;
        return r > 0 && (p.revents & events) && !(p.revents & (POLLHUP | POLLERR));
    }
    return false;
}

NTSTATUS request_arena(const ArenaRequest& q, u32& number, int& fd, std::chrono::milliseconds timeout = std::chrono::seconds(60)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        if (send(g_sock, &q, sizeof q, MSG_NOSIGNAL) == sizeof q) break;
        if ((errno != EAGAIN && errno != EINTR) || !socket_ready(POLLOUT, deadline)) return disconnect("arena request failed");
    }
    std::vector<int> fds;
    while (socket_ready(POLLIN, deadline)) {
        auto n = recv_fds(g_sock, &number, sizeof number, fds);
        if (n < 0 && errno == EAGAIN) continue;
        if (n == sizeof number && !lost()) {
            if (!number && fds.empty()) return st::NO_MEMORY;
            if (number && fds.size() == 1) {
                fd = fds[0];
                return st::SUCCESS;
            }
        }
        for (int f : fds) ::close(f);
        return disconnect("invalid arena reply");
    }
    return disconnect("arena reply missing or timed out");
}

bool can_grow(const HostMemory& ram, u64 size) {
    if (!ram.total) return true;
    const u64 reserve = std::min<u64>(ram.total / 6, 2560ull << 20);
    return ram.available >= reserve && size <= ram.available - reserve;
}

NTSTATUS add_arena(Escape& e) {
    std::lock_guard lk(g_mu);
    if (g_sock < 0 || lost()) return st::UNSUCCESSFUL;
    ArenaRequest q{e.a, 0, e.p};
    u32 number = 0;
    int fd = -1;
    if (remote()) {
        char name[48];
        fd = remote_file(q.size, name);
        if (fd < 0) return st::NO_MEMORY;
        const u32 seen = __atomic_load_n(&g_header->answers, __ATOMIC_ACQUIRE);
        if (!tell(g_sock, Remote::Arena, q.kind, q.size, name) || !remote_wait(&g_header->answers, seen, 5000) || lost()) {
            ::close(fd);
            return disconnect("remote arena reply missing or timed out");
        }
        number = __atomic_load_n(&g_header->answer, __ATOMIC_ACQUIRE);
        if (!number) return ::close(fd), st::NO_MEMORY;
    } else {
        // Only local arenas draw on this system's RAM. Remote arenas use the host's DAX mapping.
        if (!can_grow(host_memory(), q.size)) return st::NO_MEMORY;
        const NTSTATUS s = request_arena(q, number, fd);
        if (!nt_success(s)) return s;
    }
    u64 base = 0;
    NTSTATUS s = AddressSpace::get().map_view(base, q.size, MEM_MAPPED, PAGE_READWRITE, fd, 0, true, nullptr);
    ::close(fd);
    if (!nt_success(s)) return disconnect("cannot map GPU arena");
    PN_INFO("[gpu] arena %u: %llu MB at %llx", number, static_cast<unsigned long long>(q.size >> 20), static_cast<unsigned long long>(base));
    const bool upload = q.kind == Upload;
    gpu_stats_add_memory(current_pid(), upload ? q.size : 0, upload ? 0 : q.size, q.size);
    e.b = number;
    e.p = base;
    return st::SUCCESS;
}

NTSTATUS wake_reader() {
    if (lost()) return st::UNSUCCESSFUL;
    if (remote()) return tell(g_sock, Remote::Wake, 0, 0, "") ? st::SUCCESS : disconnect("remote wake failed");
    syscall(SYS_futex, &g_header->sleeping, FUTEX_WAKE, 1, nullptr, nullptr, 0);
    return st::SUCCESS;
}

// A zero-time Wait probes the reader or ring space without registering a fence waiter.
NTSTATUS check_progress(const Escape& e) {
    static thread_local GpuProgress progress;
    if (lost()) return st::UNSUCCESSFUL;
    pollfd p{g_sock, 0, 0};
    if (poll(&p, 1, 0) > 0 && (p.revents & (POLLHUP | POLLERR | POLLNVAL))) return disconnect("the Vulkan process has ended");
    if (progress.stalled(*g_header, e, std::chrono::steady_clock::now()))
        return disconnect("no progress while waiting for GPU work for 60 seconds");
    return st::TIMEOUT;
}

}  // namespace

bool gpu_remote_info(DeviceInfo& info) {
    const int fd = remote() ? remote_socket() : -1;
    if (fd < 0) return false;
    size_t got = 0;
    if (tell(fd, Remote::Info, 0, 0, ""))
        for (pollfd p{fd, POLLIN, 0}; got < sizeof info && poll(&p, 1, 5000) > 0;) {
            const ssize_t n = recv(fd, reinterpret_cast<char*>(&info) + got, sizeof info - got, 0);
            if (n <= 0) break;
            got += static_cast<size_t>(n);
        }
    ::close(fd);
    return got == sizeof info;
}

u32 gpu_submitted() { return connected() ? __atomic_load_n(&g_header->submitted, __ATOMIC_ACQUIRE) : 0; }
bool gpu_done(u32 serial) {
    return !connected() || lost() || static_cast<i32>(__atomic_load_n(&g_header->completed, __ATOMIC_ACQUIRE) - serial) >= 0;
}
bool gpu_lost() { return connected() && lost(); }
bool gpu_wait(u32 serial) {
    while (!gpu_done(serial)) {
        Escape e{Escape::kMagic, Escape::Wait, serial, 1000, 0};
        if (!nt_success(gpu_escape(e))) return false;
    }
    return connected() && !lost();
}

NTSTATUS gpu_escape(Escape& e) {
    if (e.op == Escape::Connect) return connect(e);
    if (!connected()) return st::INVALID_PARAMETER;
    switch (e.op) {
    case Escape::AddArena: return add_arena(e);
    case Escape::Known: e.b = dxgk::shared_known(e.a); return st::SUCCESS;
    case Escape::Shown: e.b = frames_shown(e.a); return st::SUCCESS;
    case Escape::Wake: return wake_reader();  // the driver has already cleared sleeping
    case Escape::Wait: {  // for submission a, up to b milliseconds
        // Paired with the ring reader's sleeping store and head check. A flush before Wait can omit Wake.
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (__atomic_load_n(&g_header->sleeping, __ATOMIC_RELAXED) && __atomic_exchange_n(&g_header->sleeping, 0, __ATOMIC_ACQ_REL)) {
            if (!nt_success(wake_reader())) return st::UNSUCCESSFUL;
        }
        if (!e.b) {
            if (!gpu_done(e.a)) return check_progress(e);
            return lost() ? st::UNSUCCESSFUL : st::SUCCESS;
        }
        const u64 start_100ns = interrupt_time_100ns();
        __atomic_fetch_add(&g_header->waiting, 1, __ATOMIC_SEQ_CST);
        NTSTATUS s = st::SUCCESS;
        for (;;) {
            const u32 seen = __atomic_load_n(&g_header->completed, __ATOMIC_ACQUIRE);
            if (lost()) {
                s = st::UNSUCCESSFUL;
                break;
            }
            if (static_cast<i32>(seen - e.a) >= 0) break;
            if (!wait_word(&g_header->completed, seen, e.b)) {
                s = check_progress(e);
                break;
            }
        }
        __atomic_fetch_sub(&g_header->waiting, 1, __ATOMIC_SEQ_CST);
        const u64 end_100ns = interrupt_time_100ns();
        if (end_100ns > start_100ns) gpu_stats_add_time(current_pid(), 0, end_100ns - start_100ns);
        return s;
    }
    }
    return st::INVALID_PARAMETER;
}

}  // namespace pn::win32k
