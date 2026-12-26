// BC4 and BC5 (RGTC). Each channel has two endpoints and sixteen 3-bit selectors.
#pragma once
#include <cstdint>

namespace rgtc {
inline void decode(const uint8_t* block, unsigned channels, bool snorm, uint8_t* out) {
    for (unsigned c = 0; c < channels; ++c, block += 8) {
        auto endpoint = [snorm](int x) {
            if (!snorm || x < 128) return x;
            return x == 128 ? -127 : x - 256;
        };
        int a = endpoint(block[0]), b = endpoint(block[1]);
        int palette[8] = {a, b, 0, 0, 0, 0, snorm ? -127 : 0, snorm ? 127 : 255};
        int n = a > b ? 7 : 5;
        for (int j = 1; j < n; ++j) {
            int v = (n - j) * a + j * b;
            palette[j + 1] = (v + (v < 0 ? -n / 2 : n / 2)) / n;
        }
        uint64_t bits = 0;
        for (int i = 0; i < 6; ++i) bits |= uint64_t(block[i + 2]) << (8 * i);
        for (int i = 0; i < 16; ++i, bits >>= 3)
            out[i * channels + c] = uint8_t(palette[bits & 7]);
    }
}
}  // namespace rgtc
