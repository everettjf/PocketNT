// clang++ -std=c++20 -O2 -pthread tests/android/id_alert.cpp -o "$TMPDIR/id-alert" && timeout 30 "$TMPDIR/id-alert"
#include "../../kernel/src/id_alert.hpp"

#include <cassert>
#include <cstdio>
#include <thread>

using pn::IdAlert;
using namespace std::chrono_literals;

int main() {
    IdAlert event;
    auto expired = IdAlert::Clock::now();
    event.post();
    event.post();
    assert(event.wait(&expired) == IdAlert::Alerted);
    assert(event.wait(&expired) == IdAlert::Timeout);
    auto deadline = IdAlert::Clock::now() + 2ms;
    assert(event.wait(&deadline) == IdAlert::Timeout);
    assert(IdAlert::Clock::now() >= deadline);
    IdAlert ack;
    constexpr unsigned rounds = 20000;
    std::thread sender([&] {
        for (unsigned i = 0; i < rounds; ++i) {
            event.post();
            assert(ack.wait() == IdAlert::Alerted);
        }
    });
    for (unsigned i = 0; i < rounds; ++i) {
        auto until = IdAlert::Clock::now() + 1us;
        auto result = event.wait(&until);
        if (result == IdAlert::Timeout) result = event.wait();
        assert(result == IdAlert::Alerted);
        assert(event.wait(&expired) == IdAlert::Timeout);
        ack.post();
    }
    sender.join();
    std::thread sleeper([&] { assert(event.wait() == IdAlert::Terminated); });
    std::this_thread::sleep_for(2ms);
    event.stop();
    event.post();
    sleeper.join();
    assert(event.wait(&expired) == IdAlert::Terminated);
    puts("IdAlert passed 20000 round trips, coalescing, timeout and termination");
}
