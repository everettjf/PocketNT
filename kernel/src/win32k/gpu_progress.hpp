#pragma once
#include <chrono>

#include "../../../driver/common/protocol.hpp"

namespace pn::win32k {

// One per waiting thread, sampled only when a wait times out. A shader can
// take time to compile before there is even a Vulkan fence to wait on.
class GpuProgress {
    using Clock = std::chrono::steady_clock;
    Clock::time_point start{}, last{};
    gpu::u32 target = 0, bytes = 0, tail = 0, completed = 0;
    bool active = false;

public:
    bool stalled(const gpu::Header& h, const gpu::Escape& e, Clock::time_point now) {
        const auto done = __atomic_load_n(&h.completed, __ATOMIC_ACQUIRE);
        const auto read = __atomic_load_n(&h.tail, __ATOMIC_ACQUIRE);
        const bool submission = e.b || e.p == gpu::Escape::kPollSubmission;
        const auto room = submission ? 0 : e.p;
        bool blocked = false;
        if (submission) {
            const auto submitted = __atomic_load_n(&h.submitted, __ATOMIC_ACQUIRE);
            blocked = int32_t(submitted - e.a) >= 0 && int32_t(done - e.a) < 0;
        } else if (room && room <= gpu::kRingSize) {
            const auto used = __atomic_load_n(&h.head, __ATOMIC_ACQUIRE) - read;
            blocked = used <= gpu::kRingSize && room > gpu::kRingSize - used;
        }
        if (!blocked) {
            active = false;
            return false;
        }
        // A gap between calls (e.g. the application was paused) is not time
        // spent blocked. Both counters wrap, so compare them for equality.
        if (!active || now - last > std::chrono::seconds(8) || target != e.a || bytes != room || tail != read || completed != done) {
            active = true;
            start = now;
            target = e.a;
            bytes = gpu::u32(room);
            tail = read;
            completed = done;
        }
        last = now;
        return now - start >= std::chrono::seconds(60);
    }
};

}  // namespace pn::win32k
