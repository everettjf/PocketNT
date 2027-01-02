// Between the Vulkan driver in a Windows process (driver/vulkan/guest.cpp) and the program with the host's Vulkan (host.cpp): starts
// that, gives both the same memory, lets one sleep until the other has written there, maps memory of the GPU for the program, and
// draws its windows. What they say to each other the kernel does not look at.
#include "vulkan.hpp"

#include <linux/futex.h>
#include <linux/memfd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <cstddef>
#include <cstring>
#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>
#include <ctime>
#include <mutex>
#include <vector>

#include "../boot.hpp"
#include "../log.hpp"
#include "../spawn.hpp"
#include "../vm.hpp"
#include "draw.hpp"
#include "gpu.hpp"
#include "internal.hpp"
#include "window.hpp"

namespace pn::win32k {

using namespace ::pntvk;

namespace {

std::mutex g_lock;
int g_socket = -1;
Header* g_header = nullptr;  // stays once it is there: the program's threads read it
u64 g_direct_hwnd = 0, g_direct_used = 0, g_direct_failed = 0;
std::atomic<u32> g_direct_last{0};

struct RawPacket {
    std::vector<u8> data;
    std::vector<int> fds;
    ~RawPacket() {
        for (int fd : fds)
            if (fd >= 0) ::close(fd);
    }
};

bool recv_raw_packet(int sock, RawPacket& out) {
    out.data.resize(4096);
    alignas(cmsghdr) char ctl[CMSG_SPACE(16 * sizeof(int))] = {};
    iovec io{out.data.data(), out.data.size()};
    msghdr m{};
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    m.msg_control = ctl;
    m.msg_controllen = sizeof ctl;
    ssize_t n;
    do n = ::recvmsg(sock, &m, MSG_CMSG_CLOEXEC);
    while (n < 0 && errno == EINTR);
    if (n <= 0) return false;
    out.data.resize(static_cast<size_t>(n));
    for (cmsghdr* c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) continue;
        const size_t count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
        for (size_t i = 0; i < count; ++i) {
            int fd = -1;
            std::memcpy(&fd, CMSG_DATA(c) + i * sizeof(int), sizeof(int));
            if (fd >= 0) out.fds.push_back(fd);
        }
    }
    return true;
}

bool send_raw_packet(int sock, const RawPacket& in) {
    alignas(cmsghdr) char ctl[CMSG_SPACE(16 * sizeof(int))] = {};
    iovec io{const_cast<u8*>(in.data.data()), in.data.size()};
    msghdr m{};
    m.msg_iov = &io;
    m.msg_iovlen = 1;
    if (!in.fds.empty()) {
        const size_t n = std::min<size_t>(in.fds.size(), 16);
        m.msg_control = ctl;
        m.msg_controllen = CMSG_SPACE(n * sizeof(int));
        cmsghdr* c = CMSG_FIRSTHDR(&m);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(n * sizeof(int));
        std::memcpy(CMSG_DATA(c), in.fds.data(), n * sizeof(int));
    }
    ssize_t r;
    do r = ::sendmsg(sock, &m, MSG_NOSIGNAL);
    while (r < 0 && errno == EINTR);
    return r == static_cast<ssize_t>(in.data.size());
}

bool wanted(u64 hwnd) {
    auto& d = display();
    return d.direct_blocked.load(std::memory_order_acquire) == hwnd || now_ms() - d.direct_watched.load(std::memory_order_acquire) < 2000;
}

bool direct_eligible(Window* w, u32 width, u32 height) {
    return g_header && __atomic_load_n(&g_header->direct_present, __ATOMIC_ACQUIRE) && !w->layered && !w->overlays && w->visible() &&
           !wanted(w->hwnd) && gpu_direct_turn(w->hwnd) && width == static_cast<u32>(w->client().width()) &&
           height == static_cast<u32>(w->client().height());
}

void direct_disable(u32 width, u32 height, u64 hwnd) {
    if (!g_header) return;
    std::lock_guard lk(g_lock);
    if (hwnd != g_direct_hwnd && (g_header->direct_width != width || g_header->direct_height != height)) return;
    __atomic_store_n(&g_header->direct_swap_id, 0, __ATOMIC_RELEASE);
}

u32 direct_ensure(u32 width, u32 height, u64 hwnd) {
    if (!width || !height) return 0;
    std::lock_guard lk(g_lock);
    if (g_socket < 0 || !g_header || g_header->lost || !__atomic_load_n(&g_header->direct_present, __ATOMIC_ACQUIRE) ||
        g_direct_failed == (u64(width) << 32 | height))
        return 0;
    const u32 cur = __atomic_load_n(&g_header->direct_swap_id, __ATOMIC_ACQUIRE);
    const u64 now = now_ms();
    if (g_direct_last && g_direct_hwnd != hwnd && now - g_direct_used < 1000) {
        if (g_header->direct_width == width && g_header->direct_height == height)
            __atomic_store_n(&g_header->direct_swap_id, 0, __ATOMIC_RELEASE);
        return 0;
    }
    if (g_direct_last && g_direct_hwnd == hwnd && g_header->direct_width == width && g_header->direct_height == height) {
        g_direct_used = now;
        if (cur) return cur;
        if (display().direct_next_id.load(std::memory_order_relaxed) == g_direct_last + 1) {
            __atomic_store_n(&g_header->direct_swap_id, g_direct_last, __ATOMIC_RELEASE);
            return g_direct_last;
        }
    }
    u32 want_id = display().direct_next_id.fetch_add(1, std::memory_order_relaxed);
    if (!want_id) want_id = display().direct_next_id.fetch_add(1, std::memory_order_relaxed);
    const MapRequest q{(u64(width) << 32) | height, want_id, kReqDirectSwap};
    if (::send(g_socket, &q, sizeof q, MSG_NOSIGNAL) != sizeof q) return 0;
    u32 ack_id = 0;
    ssize_t rn;
    do rn = ::recv(g_socket, &ack_id, sizeof ack_id, 0);
    while (rn < 0 && errno == EINTR);
    if (rn != sizeof ack_id || !ack_id) return g_direct_failed = u64(width) << 32 | height, 0;
    RawPacket pkts[kDirectSlots];
    for (u32 i = 0; i < kDirectSlots; ++i)
        if (!recv_raw_packet(g_socket, pkts[i])) return 0;

    const std::string sock_name = std::string(display().session_socket) + ".in";
    const int hs = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (hs < 0) return 0;
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    std::strncpy(a.sun_path + 1, sock_name.c_str(), sizeof a.sun_path - 2);
    const socklen_t alen = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + std::min(sock_name.size(), sizeof a.sun_path - 2));
    if (::connect(hs, reinterpret_cast<sockaddr*>(&a), alen) != 0) {
        ::close(hs);
        return 0;
    }
    DirectSwapWire wire{ack_id, width, height, kDirectSlots, hwnd};
    bool ok = ::send(hs, &wire, sizeof wire, MSG_NOSIGNAL) == sizeof wire;
    for (u32 i = 0; ok && i < kDirectSlots; ++i) ok = send_raw_packet(hs, pkts[i]);
    ::close(hs);
    if (!ok) return 0;

    g_header->direct_width = width;
    g_header->direct_height = height;
    g_direct_hwnd = hwnd, g_direct_used = now, g_direct_last = ack_id;
    __atomic_store_n(&g_header->direct_swap_id, ack_id, __ATOMIC_RELEASE);
    return ack_id;
}

Channel& channel(u32 i) { return reinterpret_cast<Channel*>(reinterpret_cast<u8*>(g_header) + kHeaderBytes)[i]; }

// Until *word is not `seen`. False: it still is, after `ms`.
bool wait_word(volatile u32* word, u32 seen, u64 ms) {
    timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += time_t(ms / 1000);
    until.tv_nsec += long(ms % 1000) * 1000000;
    if (until.tv_nsec >= 1000000000) until.tv_nsec -= 1000000000, ++until.tv_sec;
    while (__atomic_load_n(word, __ATOMIC_ACQUIRE) == seen)
        if (syscall(SYS_futex, word, FUTEX_WAIT_BITSET, seen, &until, nullptr, FUTEX_BITSET_MATCH_ANY) < 0 && errno == ETIMEDOUT)
            return __atomic_load_n(word, __ATOMIC_ACQUIRE) != seen;
    return true;
}

bool ended() {
    pollfd p{g_socket, 0, 0};
    return g_socket < 0 || (poll(&p, 1, 0) > 0 && (p.revents & (POLLHUP | POLLERR | POLLNVAL)));
}

NTSTATUS connect(Escape& e) {
    std::lock_guard lk(g_lock);
    if (!g_header) {
        if (!vulkan_available()) return st::NOT_SUPPORTED;
        const int mem = static_cast<int>(syscall(SYS_memfd_create, "pntvk", MFD_CLOEXEC));
        if (mem < 0 || ftruncate(mem, kSharedBytes) != 0) {
            if (mem >= 0) ::close(mem);
            return st::NO_MEMORY;
        }
        u64 base = 0;
        const NTSTATUS s = AddressSpace::get().map_view(base, kSharedBytes, MEM_MAPPED, PAGE_READWRITE, mem, 0, true, nullptr);
        int sv[2];
        if (!nt_success(s) || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) != 0) {
            ::close(mem);
            return nt_success(s) ? st::INSUFFICIENT_RESOURCES : s;
        }
        const int pid = spawn_vulkan({sv[1], mem, log_fd()});
        ::close(sv[1]);
        ::close(mem);
        g_header = reinterpret_cast<Header*>(base);
        g_socket = sv[0];
        if (pid < 0) g_header->lost = 1;
        else PN_INFO("[vulkan] started, process %d", pid);
        if (pid >= 0 && (!wait_word(&g_header->ready, 0, 10000) || g_header->version != kProtocolVersion)) {
            logf("[vulkan] the host's program does not answer");
            g_header->lost = 1;
        }
    }
    if (g_header->lost) return st::UNSUCCESSFUL;
    e.p = reinterpret_cast<u64>(g_header);
    return st::SUCCESS;
}

NTSTATUS map(Escape& e) {
    std::lock_guard lk(g_lock);
    const u64 size = e.p;
    if (ended() || !size || size > kMaxMapBytes || (size & 0xFFF)) return st::INVALID_PARAMETER;
    const MapRequest ask{size, e.a, 0};
    u32 id = 0;
    std::vector<int> fds;
    if (send(g_socket, &ask, sizeof ask, MSG_NOSIGNAL) != sizeof ask || recv_fds(g_socket, &id, sizeof id, fds) != sizeof id || !id || fds.size() != 1) {
        for (int fd : fds) ::close(fd);
        return st::NO_MEMORY;
    }
    u64 base = 0;
    const NTSTATUS s = AddressSpace::get().map_view(base, size, MEM_MAPPED, PAGE_READWRITE, fds[0], 0, true, nullptr);
    ::close(fds[0]);
    if (!nt_success(s)) return s;
    e.p = base;
    gpu_stats_add_memory(current_pid(), size, 0, size);
    return st::SUCCESS;
}

NTSTATUS present(const PresentWindow& pw) {
    if (!pw.hwnd || !pw.pixels || !pw.width || !pw.height || pw.pitch < pw.width * 4u) return st::INVALID_PARAMETER;
    bool eligible = false;
    {
        UserGuard lock;
        Window* w = window(pw.hwnd);
        if (!w) return st::INVALID_PARAMETER;
        const Rect to{0, 0, w->client().width(), w->client().height()};
        const Rect from{0, 0, static_cast<i32>(pw.width), static_cast<i32>(pw.height)};
        if (to.empty()) return st::SUCCESS;
        auto b = std::make_shared<Bitmap>();
        b->width = from.right;
        b->height = from.bottom;
        b->dib_bits = pw.pixels;
        b->dib_stride = static_cast<i32>(pw.pitch);
        const u64 h = window_dc(w, false);
        if (auto d = dc_get(h)) put_frame(*d, to, *b, from, pw.rgba != 0);
        release_dc(h);
        if (auto& f = display().direct_flip; f.hwnd == w->hwnd) f.copied = f.ended = f.seq.load();
        eligible = direct_eligible(w, pw.width, pw.height);
    }
    if (eligible) direct_ensure(pw.width, pw.height, pw.hwnd);
    else direct_disable(pw.width, pw.height, pw.hwnd);
    return st::SUCCESS;
}

NTSTATUS direct_present(const DirectPresentWindow& pw) {
    if (!pw.hwnd || !pw.width || !pw.height || !pw.swap_id || pw.slot >= kDirectSlots) return st::INVALID_PARAMETER;
    bool ok = false;
    {
        UserGuard lock;
        Window* w = window(pw.hwnd);
        if (!w) return st::INVALID_PARAMETER;
        ok = direct_eligible(w, pw.width, pw.height) && pw.swap_id == g_direct_last;
        if (ok) {
            auto& f = display().direct_flip;
            f.swap_id = pw.swap_id;
            f.slot = pw.slot;
            f.pid = current_pid();
            f.hwnd = w->hwnd;
            f.at = now_ms();
            f.rect = w->view_w ? Rect{0, 0, w->view_w, w->view_h} : w->client();
            f.seq.fetch_add(1, std::memory_order_release);
            display().ev.notify_all();
        }
    }
    if (!ok) {
        direct_disable(pw.width, pw.height, pw.hwnd);
        return st::UNSUCCESSFUL;
    }
    return st::SUCCESS;
}

}  // namespace

NTSTATUS vulkan_escape(Escape& e) {
    if (e.op == Escape::Connect) return connect(e);
    if (!g_header) return st::INVALID_PARAMETER;
    switch (e.op) {
    case Escape::Map: return map(e);
    case Escape::Present: return e.p ? present(*gp<PresentWindow>(e.p)) : st::INVALID_PARAMETER;
    case Escape::DirectPresent: return e.p ? direct_present(*gp<DirectPresentWindow>(e.p)) : st::INVALID_PARAMETER;
    case Escape::Wake:
        if (e.a >= kChannels) return st::INVALID_PARAMETER;
        syscall(SYS_futex, &channel(e.a).asked, FUTEX_WAKE, 1, nullptr, nullptr, 0);
        return st::SUCCESS;
    case Escape::Wait:
        if (e.a >= kChannels) return st::INVALID_PARAMETER;
        if (wait_word(&channel(e.a).answered, e.b, std::min<u64>(e.p, 10000))) return st::SUCCESS;
        if (std::lock_guard lk(g_lock); !ended()) return st::TIMEOUT;
        if (!__atomic_exchange_n(&g_header->lost, 1u, __ATOMIC_ACQ_REL)) logf("[vulkan] the host's program has ended");
        return st::UNSUCCESSFUL;
    default: return st::INVALID_PARAMETER;
    }
}

}  // namespace pn::win32k
