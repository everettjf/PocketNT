// Standalone host regression:
//   c++ -std=c++20 -pthread tests/host/ntsync.cpp kernel/src/nt/ntsync.cpp -o ntsync-test && ./ntsync-test
#include "../../kernel/src/nt/ntsync.hpp"

#include <sched.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

// Minimal log stubs for standalone compilation without log.cpp.
namespace pn {
int g_verbose = 0;
bool log_details() { return false; }
void logf(const char*, ...) {}
}  // namespace pn

int main() {
    unsigned checks = 0;
    auto check = [&](bool ok, const char* name) {
        if (!ok) {
            std::fprintf(stderr, "FAIL %s\n", name);
            std::exit(1);
        }
        ++checks;
    };

    // 1. Concurrent dev_fd() open from many threads must return the exact same fd.
    {
        constexpr int kThreads = 16;
        int fds[kThreads];
        std::atomic<bool> go{false};
        std::vector<std::thread> ts;
        ts.reserve(kThreads);
        for (int i = 0; i < kThreads; ++i) {
            ts.emplace_back([&, i] {
                while (!go.load(std::memory_order_acquire)) {}
                fds[i] = pn::ntsync::dev_fd();
            });
        }
        go.store(true, std::memory_order_release);
        for (auto& t : ts) t.join();
        for (int i = 1; i < kThreads; ++i) check(fds[i] == fds[0], "concurrent dev_fd returns same fd");
    }

    if (!pn::ntsync::available()) {
        std::printf("PASS %u ntsync checks (/dev/ntsync not available on this host)\n", checks);
        return 0;
    }

    check(pn::ntsync::dev_fd() >= 256, "dev_fd relocated above reserved session fds");

    // 2. Detaching an ntsync object while multiple threads are blocked in ntsync::wait()
    //    must wake all waiters promptly, drain in-flight ioctls, and preserve state.
    {
        constexpr int kWaiters = 4;
        std::atomic<int> obj_fd{pn::ntsync::create_event(false, false)};
        std::atomic<uint32_t> in_use{0};
        check(obj_fd.load() >= 256, "create_event for detach test");

        std::mutex mu;
        std::vector<int> alerts;
        std::atomic<int> entered{0};
        std::atomic<int> woken_by_detach{0};
        std::vector<std::thread> waiters;
        waiters.reserve(kWaiters);

        for (int i = 0; i < kWaiters; ++i) {
            int afd = pn::ntsync::create_event(true, false);
            check(afd >= 256, "create_event for waiter alert_fd");
            alerts.push_back(afd);
        }

        for (int i = 0; i < kWaiters; ++i) {
            waiters.emplace_back([&, i] {
                in_use.fetch_add(1, std::memory_order_seq_cst);
                int fd = obj_fd.load(std::memory_order_seq_cst);
                if (fd < 0) {
                    in_use.fetch_sub(1, std::memory_order_seq_cst);
                    woken_by_detach.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                entered.fetch_add(1, std::memory_order_release);
                uint32_t f = static_cast<uint32_t>(fd);
                uint32_t idx = 0;
                int r = pn::ntsync::wait(&f, 1, false, static_cast<uint32_t>(i + 1), UINT64_MAX,
                                         static_cast<uint32_t>(alerts[i]), idx);
                in_use.fetch_sub(1, std::memory_order_seq_cst);
                if (r == 0 && idx == 1 && obj_fd.load(std::memory_order_seq_cst) < 0) {
                    woken_by_detach.fetch_add(1, std::memory_order_relaxed);
                }
            });
        }

        while (entered.load(std::memory_order_acquire) < kWaiters) ::sched_yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        // Perform the exact Object::detach_ntsync() protocol under mu.
        auto t0 = std::chrono::steady_clock::now();
        {
            std::lock_guard lk(mu);
            int fd = obj_fd.exchange(-1, std::memory_order_seq_cst);
            for (int afd : alerts) pn::ntsync::event_set(afd);
            while (in_use.load(std::memory_order_seq_cst) != 0) ::sched_yield();
            bool man = false, sig = true;
            check(pn::ntsync::event_read(fd, &man, &sig) && !man && !sig, "state intact after detach drain");
            ::close(fd);
        }
        for (auto& t : waiters) t.join();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        check(woken_by_detach.load() == kWaiters, "all waiters woken by detach");
        check(ms < 1000, "detach woke waiters promptly");
        for (int afd : alerts) ::close(afd);
    }

    // 3. WaitAll atomicity: never reports success unless every object is actually acquired,
    //    and never consumes one object when another in the set is unsignaled.
    {
        int ev1 = pn::ntsync::create_event(false, true);   // signaled auto-reset
        int ev2 = pn::ntsync::create_event(false, false);  // unsignaled auto-reset
        check(ev1 >= 256 && ev2 >= 256, "create_event for WaitAll test");

        uint32_t pair[2] = {static_cast<uint32_t>(ev1), static_cast<uint32_t>(ev2)};
        uint32_t idx = 0;
        // Must time out immediately AND leave ev1 still signaled.
        int r = pn::ntsync::wait(pair, 2, true, 1, 0, 0, idx);
        check(r == 2, "WaitAll fails when second object is unsignaled");
        bool man = false, sig1 = false, sig2 = false;
        check(pn::ntsync::event_read(ev1, &man, &sig1) && sig1, "ev1 remains signaled after failed WaitAll");
        check(pn::ntsync::event_read(ev2, &man, &sig2) && !sig2, "ev2 remains unsignaled");

        // Contended WaitAll: only one of two threads can acquire both auto-reset events.
        std::atomic<int> successes{0};
        for (int round = 0; round < 500; ++round) {
            pn::ntsync::event_set(ev1);
            pn::ntsync::event_set(ev2);
            std::atomic<bool> go{false};
            std::atomic<int> round_wins{0};
            auto worker = [&](uint32_t tid) {
                while (!go.load(std::memory_order_acquire)) {}
                uint32_t widx = 0;
                int wr = pn::ntsync::wait(pair, 2, true, tid, 0, 0, widx);
                if (wr == 0) round_wins.fetch_add(1, std::memory_order_relaxed);
            };
            std::thread t1(worker, 1), t2(worker, 2);
            go.store(true, std::memory_order_release);
            t1.join();
            t2.join();
            check(round_wins.load() == 1, "exactly one thread wins contended WaitAll");
            check(pn::ntsync::event_read(ev1, &man, &sig1) && !sig1, "ev1 consumed by WaitAll winner");
            check(pn::ntsync::event_read(ev2, &man, &sig2) && !sig2, "ev2 consumed by WaitAll winner");
            successes.fetch_add(1);
        }
        check(successes.load() == 500, "all 500 contended WaitAll rounds atomic");
        ::close(ev1);
        ::close(ev2);
    }

    // 4. Abandoned mutex propagates EOWNERDEAD through mutex_read(..., &abandoned).
    {
        int mfd = pn::ntsync::create_mutex(42, 1);
        check(mfd >= 256, "create_mutex for abandon test");
        check(pn::ntsync::mutex_kill(mfd, 42), "mutex_kill abandons owned mutex");
        uint32_t ow = 99, cnt = 99;
        bool ab = false;
        check(pn::ntsync::mutex_read(mfd, &ow, &cnt, &ab), "mutex_read succeeds on abandoned mutex");
        check(ab && ow == 0 && cnt == 0, "mutex_read reports abandoned=true, owner=0, count=0");
        ::close(mfd);
    }

    std::printf("PASS %u ntsync checks (with live /dev/ntsync)\n", checks);
    return 0;
}
