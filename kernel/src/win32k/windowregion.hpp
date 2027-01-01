#pragma once
#include "draw.hpp"
#include "window.hpp"

namespace pn::win32k {

// Enumerate the part of this window that can be displayed, in desktop coordinates.
// SetWindowRgn rectangles are relative to the window origin, not the client origin.
template <class Emit> inline void in_window_region(Window* w, const Rect& limit, Emit emit) {
    const Rect wr = w->rect(), r = intersect(limit, wr);
    if (r.empty()) return;
    if (!w->has_shape) {
        emit(r);
        return;
    }
    for (const Rect& part : w->shape) {
        const Rect q = intersect(r, offset(part, wr.left, wr.top));
        if (!q.empty()) emit(q);
    }
}

}  // namespace pn::win32k
