#include "../../kernel/src/win32k/gpu_progress.hpp"

#include <cassert>
#include <chrono>

using pn::win32k::GpuProgress;

static auto at(int seconds) {
    return std::chrono::steady_clock::time_point{std::chrono::seconds{seconds + 1}};
}

static gpu::Escape wait_for(gpu::u32 serial, gpu::u32 ms = 1000, gpu::u64 bytes = 0) {
    return {gpu::Escape::kMagic, gpu::Escape::Wait, serial, ms, bytes};
}

static void check_unchanged(const gpu::Header& h, const gpu::Escape& e, bool should_stall) {
    GpuProgress p;
    for (int t = 0; t <= 60; ++t)
        assert(p.stalled(h, e, at(t)) == (should_stall && t == 60));
}

static void slow_progress() {
    gpu::Header h{.head = 1024, .submitted = 5};
    const auto e = wait_for(5);
    GpuProgress p;
    // Each counter moves only every 90 s. Either one must restart the timer.
    for (int t = 0; t <= 240; ++t) {
        if (t == 45 || t == 135) h.tail = h.tail + 8;
        if (t == 90 || t == 180) h.completed = h.completed + 1;
        assert(p.stalled(h, e, at(t)) == (t == 240));
    }
}

static void idle_gap() {
    gpu::Header h{.submitted = 1};
    const auto e = wait_for(1);
    GpuProgress p;
    for (int t = 0; t <= 52; ++t) assert(!p.stalled(h, e, at(t)));
    // A 9 s gap restarts the window at 61 s. The last 8 s gap still counts.
    for (int t = 61; t <= 113; ++t) assert(!p.stalled(h, e, at(t)));
    assert(p.stalled(h, e, at(121)));
}

int main() {
    gpu::Header h{.completed = 3, .submitted = 5};
    check_unchanged(h, wait_for(5), true);
    check_unchanged(h, wait_for(6), false);  // not submitted
    check_unchanged(h, wait_for(3), false);  // already completed
    check_unchanged(h, wait_for(5, 0), false);  // probe
    check_unchanged(h, wait_for(5, 0, gpu::Escape::kPollSubmission), true);
    check_unchanged(h, wait_for(6, 0, gpu::Escape::kPollSubmission), false);
    check_unchanged(h, wait_for(3, 0, gpu::Escape::kPollSubmission), false);

    h.completed = UINT32_MAX - 1;
    h.submitted = 1;
    check_unchanged(h, wait_for(0, 0, gpu::Escape::kPollSubmission), true);
    check_unchanged(h, wait_for(UINT32_MAX), true);
    check_unchanged(h, wait_for(1), true);
    h.completed = 1;
    check_unchanged(h, wait_for(UINT32_MAX), false);

    // 64 bytes free across the counter wrap, with no outstanding submissions.
    gpu::Header ring{.head = gpu::kRingSize - 128, .tail = UINT32_MAX - 63};
    check_unchanged(ring, wait_for(0, 0, 64), false);
    check_unchanged(ring, wait_for(0, 0, 72), true);
    check_unchanged(ring, wait_for(0, 0, gpu::kRingSize), true);
    check_unchanged(ring, wait_for(0, 0, gpu::kRingSize + 1), false);

    slow_progress();
    idle_gap();
}
