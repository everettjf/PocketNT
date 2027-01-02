// Standalone host regression: c++ -std=c++20 -pthread tests/host/ke_rpc.cpp -o ke-rpc && ./ke-rpc
#include "../../kernel/src/ke_pool.hpp"

#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

namespace {

unsigned g_checks = 0;

void check(bool ok, const char* name) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", name);
        std::exit(1);
    }
    ++g_checks;
}

bool send_u32(int fd, uint32_t v) {
    ssize_t n;
    do n = ::send(fd, &v, sizeof v, MSG_NOSIGNAL);
    while (n < 0 && errno == EINTR);
    return n == static_cast<ssize_t>(sizeof v);
}

pn::ke::RecvStatus recv_u32(int fd, uint32_t& out) {
    char buf[4];
    size_t got = 0;
    while (got < sizeof buf) {
        ssize_t n;
        do n = ::recv(fd, buf + got, sizeof buf - got, 0);
        while (n < 0 && errno == EINTR);
        if (n == 0) return got == 0 ? pn::ke::RecvStatus::PeerClosedEmpty : pn::ke::RecvStatus::Error;
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return pn::ke::RecvStatus::Timeout;
            if (got == 0 && errno == ECONNRESET) return pn::ke::RecvStatus::PeerClosedEmpty;
            return pn::ke::RecvStatus::Error;
        }
        got += static_cast<size_t>(n);
    }
    std::memcpy(&out, buf, sizeof out);
    return pn::ke::RecvStatus::Ok;
}

int make_listener(sockaddr_un& addr, socklen_t& len) {
    int s = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    check(s >= 0, "socket listener");
    std::memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    const int n = std::snprintf(addr.sun_path + 1, sizeof(addr.sun_path) - 1, "pocketnt.test.ke_rpc.%d", ::getpid());
    len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + n);
    check(::bind(s, reinterpret_cast<sockaddr*>(&addr), len) == 0, "bind listener");
    check(::listen(s, 16) == 0, "listen");
    return s;
}

int connect_with_timeout(const sockaddr_un& addr, socklen_t len, int timeout_ms) {
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), len) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

}  // namespace

int main() {
    sockaddr_un addr{};
    socklen_t len = 0;
    int listener = make_listener(addr, len);

    // 1. Slow reply exceeding SO_RCVTIMEO must NOT execute the request twice.
    {
        std::atomic<int> exec_count{0};
        std::atomic<bool> stop{false};
        std::thread server([&] {
            while (!stop.load()) {
                pollfd p{listener, POLLIN, 0};
                if (::poll(&p, 1, 20) <= 0) continue;
                int c = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
                if (c < 0) continue;
                for (;;) {
                    uint32_t req = 0;
                    if (recv_u32(c, req) != pn::ke::RecvStatus::Ok) break;
                    exec_count.fetch_add(1);
                    if (req == 2) std::this_thread::sleep_for(std::chrono::milliseconds(150));  // slower than 50 ms timeout
                    if (!send_u32(c, req + 100)) break;
                }
                ::close(c);
            }
        });

        pn::ke::PeerPool pool;
        uint32_t reply = 0;
        auto do_call = [&](uint32_t req) {
            reply = 0;
            return pn::ke::rpc_roundtrip(
                pool, 42,
                [&]() { return connect_with_timeout(addr, len, 50); },
                [&](int fd) { return send_u32(fd, req); },
                [&](int fd) { return recv_u32(fd, reply); },
                [&]() { reply = 0; });
        };

        check(do_call(1) && reply == 101, "warm persistent connection");
        check(pool.size() == 1, "connection kept in pool");
        check(exec_count.load() == 1, "first call executed once");

        // Second call uses the kept connection and times out while the server is still working.
        check(!do_call(2), "slow call times out");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        check(exec_count.load() == 2, "slow call executed exactly once (no duplicate retry)");

        stop.store(true);
        server.join();
    }

    // 2. Partial reply followed by peer close must NOT retry.
    {
        std::atomic<int> exec_count{0};
        std::atomic<bool> stop{false};
        std::thread server([&] {
            while (!stop.load()) {
                pollfd p{listener, POLLIN, 0};
                if (::poll(&p, 1, 20) <= 0) continue;
                int c = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
                if (c < 0) continue;
                for (;;) {
                    uint32_t req = 0;
                    if (recv_u32(c, req) != pn::ke::RecvStatus::Ok) break;
                    exec_count.fetch_add(1);
                    if (req == 3) {
                        uint8_t partial = 0xAA;
                        ::send(c, &partial, 1, MSG_NOSIGNAL);
                        break;  // close mid-reply
                    }
                    if (!send_u32(c, req + 100)) break;
                }
                ::close(c);
            }
        });

        pn::ke::PeerPool pool;
        uint32_t reply = 0;
        auto do_call = [&](uint32_t req) {
            reply = 0;
            return pn::ke::rpc_roundtrip(
                pool, 43,
                [&]() { return connect_with_timeout(addr, len, 500); },
                [&](int fd) { return send_u32(fd, req); },
                [&](int fd) { return recv_u32(fd, reply); },
                [&]() { reply = 0; });
        };

        check(do_call(1) && reply == 101, "warm connection for partial-reply test");
        check(!do_call(3), "partial reply fails without retry");
        check(exec_count.load() == 2, "partial reply executed exactly once");

        stop.store(true);
        server.join();
    }

    // 3. Idle connection evicted/closed by peer before reading MUST retry cleanly once.
    {
        std::atomic<int> exec_count{0};
        std::atomic<bool> stop{false};
        std::thread server([&] {
            while (!stop.load()) {
                pollfd p{listener, POLLIN, 0};
                if (::poll(&p, 1, 20) <= 0) continue;
                int c = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
                if (c < 0) continue;
                uint32_t req = 0;
                if (recv_u32(c, req) == pn::ke::RecvStatus::Ok) {
                    exec_count.fetch_add(1);
                    send_u32(c, req + 100);
                }
                // Close immediately after first request on conn 1 so conn 1 is stale for the next call.
                ::close(c);
            }
        });

        pn::ke::PeerPool pool;
        uint32_t reply = 0;
        auto do_call = [&](uint32_t req) {
            reply = 0;
            return pn::ke::rpc_roundtrip(
                pool, 44,
                [&]() { return connect_with_timeout(addr, len, 500); },
                [&](int fd) { return send_u32(fd, req); },
                [&](int fd) { return recv_u32(fd, reply); },
                [&]() { reply = 0; });
        };

        check(do_call(1) && reply == 101, "first call before peer close");
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        check(do_call(2) && reply == 102, "stale connection retries cleanly");
        check(exec_count.load() == 2, "stale retry executed once per call");

        stop.store(true);
        server.join();
    }

    // 4. Process-wide pool enforces kCap across concurrent threads.
    {
        pn::ke::PeerPool pool;
        std::vector<std::thread> threads;
        for (int t = 0; t < 16; ++t) {
            threads.emplace_back([&, t] {
                for (int i = 0; i < 4; ++i) {
                    int sv[2];
                    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0) {
                        ::close(sv[1]);
                        pool.put(1000 + t * 10 + i, sv[0]);
                    }
                }
            });
        }
        for (auto& th : threads) th.join();
        check(pool.size() <= pn::ke::PeerPool::kCap, "process-wide pool bounded by kCap");
    }

    ::close(listener);
    std::printf("PASS %u ke_rpc checks\n", g_checks);
    return 0;
}
