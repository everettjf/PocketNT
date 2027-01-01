// An INPUT_TRANSFORM describes the consumer at the time a real pointer
// message was delivered, not its later window or composition geometry.
#pragma once
#include <cstdint>

namespace pn::win32k {

struct PointerInputTransform {
    float m[4][4];
};
static_assert(sizeof(PointerInputTransform) == 64);

// Row-vector client coordinates to screen coordinates. For the compositor's
// Matrix {a,b,c,d,x,y}, pass the translated screen origin as tx,ty.
constexpr PointerInputTransform affine_pointer_transform(float a, float b, float c, float d, float tx, float ty) {
    return {{{a,b,0,0}, {c,d,0,0}, {0,0,1,0}, {tx,ty,0,1}}};
}

// Internal delivery path only: record the actual consumer and pointer ID of
// the retrieved pointer frame. A null transform means that frame has no
// input transform, so the public query must report ERROR_NO_DATA.
void remember_pointer_transform(std::uint32_t tid, std::uint64_t hwnd, std::uint32_t id,
                                const PointerInputTransform* matrix);
void forget_pointer_transform();

}  // namespace pn::win32k
