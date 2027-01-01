// GetPointerInputTransform: only the current thread's actual delivered
// sample is available, never an arbitrary visual or an invented identity.
#include "pointer_transform.hpp"

#include <cmath>
#include <cstring>

#include "../syscall.hpp"
#include "../vm.hpp"
#include "window.hpp"

namespace pn::win32k {

namespace {
struct Sample {
    u32 tid = 0, id = 0;
    u64 hwnd = 0;
    bool has_transform = false;
    PointerInputTransform matrix{};
};
thread_local Sample sample;

bool own_consumer(u32 tid, u64 hwnd) {
    Window* w = window(hwnd);
    return w && w->hwnd == hwnd && !w->dead && !w->destroying &&
           w->tid == tid && w->pid == current_pid();
}
}

void forget_pointer_transform() { sample = {}; }

void remember_pointer_transform(u32 tid, u64 hwnd, u32 id, const PointerInputTransform* matrix) {
    forget_pointer_transform();
    if (!tid || !id || !own_consumer(tid, hwnd)) return;
    sample.tid = tid;
    sample.hwnd = hwnd;
    sample.id = id;
    if (!matrix) return;
    // Do not turn a malformed or unsupported transform into an identity.
    for (const auto& row : matrix->m)
        for (float x : row)
            if (!std::isfinite(x)) return;
    sample.matrix = *matrix;
    sample.has_transform = true;
}

// NtUserGetPointerInputTransform(pointerId, historyCount, INPUT_TRANSFORM*).
// The current provider has one real sample, not a fabricated history array.
NTSYS(NtUserGetPointerInputTransform) {
    auto fail = [&](u32 error) -> u64 { set_last_error(c, error); return 0; };
    if (!c.th || !c.arg(2) || c.arg32(1) != 1 || !sample.id || c.arg32(0) != sample.id ||
        sample.tid != static_cast<u32>(c.th->tid) || !own_consumer(sample.tid, sample.hwnd))
        return fail(87);  // ERROR_INVALID_PARAMETER: no matching available current frame
    if (!sample.has_transform) return fail(232);  // ERROR_NO_DATA: use ScreenToClient
    if (!AddressSpace::get().writable(c.arg(2), sizeof sample.matrix))
        return fail(998);  // ERROR_NOACCESS
    std::memcpy(gp<void>(c.arg(2)), &sample.matrix, sizeof sample.matrix);
    return 1;
}

}  // namespace pn::win32k
