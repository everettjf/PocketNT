// Use the kernel's socket path without starting a Windows session.
#include <cassert>
#include <thread>

#include "../../kernel/src/win32k/gpu.cpp"

void pn::logf(const char*, ...) {}

using namespace pn;
using namespace pn::win32k;
using namespace std::chrono_literals;

static void check_reply(bool stall) {
    Header h{.completed = 3, .submitted = 5};
    g_header = &h;
    int sockets[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets));
    g_sock = sockets[0];
    assert(!fcntl(g_sock, F_SETFL, O_NONBLOCK));
    const int peer = sockets[1];
    const ArenaRequest q{Upload, 0, 65536};
    u32 number = 0;
    int fd = -1;
    if (!stall) {
        u32 id = 0;
        assert(send_fds(peer, &id, sizeof id, {}));
        assert(request_arena(q, number, fd) == st::NO_MEMORY && !lost() && fd < 0);
        id = 1;
        assert(send_fds(peer, &id, sizeof id, {peer}));
        assert(request_arena(q, number, fd) == st::SUCCESS && number == id && fd >= 0 && !lost());
        assert(fcntl(fd, F_GETFD) & FD_CLOEXEC);
        close(fd);
        assert(send_fds(peer, &id, sizeof id, {peer, peer}));  // invalid answer
    }
    // Device loss must wake waiters without retiring the pending work.
    std::thread waiter([&] { assert(wait_word(&h.completed, 3, 2000) && lost()); });
    assert(request_arena(q, number, fd, 50ms) == st::UNSUCCESSFUL);
    waiter.join();
    assert(lost() && h.completed == 3);
    assert(!send_fds(peer, &number, sizeof number, {peer}));  // no late reply
    close(peer);
    close(g_sock);
    g_sock = -1;
    g_header = nullptr;
}

int main() {
    constexpr u64 mb = 1u << 20;
    assert(can_grow({6144 * mb, 1088 * mb}, 64 * mb));
    assert(!can_grow({6144 * mb, 1088 * mb}, 64 * mb + 1));
    assert(can_grow({24576 * mb, 2624 * mb}, 64 * mb));
    assert(!can_grow({24576 * mb, 2400 * mb}, 64 * mb));
    assert(!can_grow({24576 * mb, 2600 * mb}, UINT64_MAX));
    check_reply(true);
    check_reply(false);
}
