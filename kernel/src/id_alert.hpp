// A single consumer per thread. An alert posted before the wait stays pending,
// and multiple outstanding alerts coalesce. No process-wide wait lock is needed.
#pragma once
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>

namespace pn {
class IdAlert {
    enum : uint32_t { Idle, Waiting, Posted, Stopped };
    std::atomic<uint32_t> state{Idle};
    static_assert(decltype(state)::is_always_lock_free && sizeof(state) == sizeof(uint32_t));
    void wake() { syscall(SYS_futex, &state, FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0); }

public:
    using Clock = std::chrono::steady_clock;
    enum Result { Alerted, Timeout, Terminated };

    void post() {
        uint32_t seen = state.load();
        while (seen != Stopped && seen != Posted) {
            if (state.compare_exchange_weak(seen, Posted)) {
                if (seen == Waiting) wake();
                return;
            }
        }
    }
    void stop() {
        if (state.exchange(Stopped) == Waiting) wake();
    }
    Result wait(const Clock::time_point* deadline = nullptr) {
        timespec until{};
        if (deadline) {
            auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline->time_since_epoch()).count();
            if (ns > 0) until = {time_t(ns / 1000000000), long(ns % 1000000000)};
        }
        for (;;) {
            uint32_t seen = state.load();
            if (seen == Stopped) return Terminated;
            if (seen == Posted) {
                if (state.compare_exchange_strong(seen, Idle)) return Alerted;
                continue;
            }
            if (deadline && Clock::now() >= *deadline) {
                // A racing post either wins here or remains pending for the next wait.
                if (state.compare_exchange_strong(seen, Idle)) return Timeout;
                continue;
            }
            if (seen == Idle && !state.compare_exchange_strong(seen, Waiting)) continue;
            // The kernel compares the word when parking. Absolute monotonic
            // deadlines do not get extended by signals or a spurious wakeup.
            if (syscall(SYS_futex, &state, FUTEX_WAIT_BITSET_PRIVATE, Waiting, deadline ? &until : nullptr,
                        nullptr, FUTEX_BITSET_MATCH_ANY) < 0 && errno == ETIMEDOUT) {
                seen = Waiting;
                if (state.compare_exchange_strong(seen, Idle)) return Timeout;
            }
        }
    }
};
}  // namespace pn
