#pragma once
#include <cstdint>
#include <cstddef>

namespace pn::win32k::frame_pixels {
// Preserve the R10G10B10A2 to BGRA8 conversion, including the two-bit alpha.
inline uint32_t rgb10(uint32_t v) {
    return (v >> 30) * 0x55000000u | (v >> 2 & 255) << 16 | (v >> 12 & 255) << 8 | (v >> 22 & 255);
}
inline void copy_rgb10(uint32_t* __restrict out, const uint32_t* __restrict in, size_t n, uint32_t opaque) {
    // Both loops auto-vectorize on ARM64. Opaque windows do not need the alpha conversion.
    if (opaque == 0xff000000u) {
        for (size_t i = 0; i < n; ++i) out[i] = rgb10(in[i]) | 0xff000000u;
    } else {
        for (size_t i = 0; i < n; ++i) out[i] = rgb10(in[i]) | opaque;
    }
}
}  // namespace pn::win32k::frame_pixels
