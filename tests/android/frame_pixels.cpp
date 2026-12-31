#include "../../kernel/src/win32k/frame_pixels.hpp"
#include <array>
#include <cassert>
#include <random>

int main() {
    std::mt19937 random(48);
    std::array<uint32_t, 1027> in, out;
    for (auto opaque : {0u, 0xff000000u})
        for (size_t n = 0; n < in.size() - 2; ++n) {
            for (auto& v : in) v = random();
            out.fill(0x12345678);
            pn::win32k::frame_pixels::copy_rgb10(out.data() + 1, in.data() + 1, n, opaque);
            for (size_t i = 1; i <= n; ++i) {
                uint32_t v = in[i];
                assert(out[i] == (opaque | (v >> 30) * 0x55000000u | (v >> 2 & 255) << 16 | (v >> 12 & 255) << 8 | (v >> 22 & 255)));
            }
            assert(out[0] == 0x12345678 && out[n + 1] == 0x12345678);
        }
}
