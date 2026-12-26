// Host test: compile with C++17 and Vulkan headers. No Vulkan runtime needed.
#include "../driver/gpu/formats.hpp"
#include "../driver/gpu/rgtc.hpp"
#include <cassert>
#include <cstring>

int main() {
    using namespace gpu;
    // Xclipse 940 exposes BC1-3 but no sampled formats at Vulkan IDs 139-146.
    configure_bc([](VkFormat f) { return f < VK_FORMAT_BC4_UNORM_BLOCK; });
    for (unsigned id = 70; id <= 78; ++id) assert(!format_of(id).decode);
    for (unsigned id = 79; id <= 84; ++id) {
        auto f = format_of(id);
        assert(f.block == 4 && f.bytes == (id < 82 ? 8 : 16));
        assert(f.decode == (id < 82 ? 4 : 5));
    }
    assert(format_of(80).color == VK_FORMAT_R8_UNORM);
    assert(format_of(81).color == VK_FORMAT_R8_SNORM);
    assert(format_of(83).color == VK_FORMAT_R8G8_UNORM);
    assert(format_of(84).color == VK_FORMAT_R8G8_SNORM);
    assert(format_of(96).decode == 6 && format_of(99).decode == 7);
    configure_bc([](VkFormat f) { return f != VK_FORMAT_BC5_SNORM_BLOCK; });
    assert(!format_of(80).decode && format_of(82).decode && !format_of(98).decode);
    configure_bc([](VkFormat) { return true; });
    assert(format_of(81).color == VK_FORMAT_BC4_SNORM_BLOCK);
    assert(format_of(84).color == VK_FORMAT_BC5_SNORM_BLOCK);

    // Select indices 0..7 twice, including the selectors crossing byte boundaries.
    uint8_t block[] = {210, 0, 0x88, 0xc6, 0xfa, 0x88, 0xc6, 0xfa,
                       10, 110, 0x88, 0xc6, 0xfa, 0x88, 0xc6, 0xfa};
    uint8_t out[32];
    rgtc::decode(block, 2, false, out);
    const int r[] = {210, 0, 180, 150, 120, 90, 60, 30};
    const int g[] = {10, 110, 30, 50, 70, 90, 0, 255};
    for (int i = 0; i < 16; ++i) assert(out[i * 2] == r[i % 8] && out[i * 2 + 1] == g[i % 8]);
    block[0] = 128;
    block[1] = 123;
    block[8] = 70;
    block[9] = uint8_t(-70);
    rgtc::decode(block, 2, true, out);
    const int sr[] = {-127, 123, -77, -27, 23, 73, -127, 127};
    const int sg[] = {70, -70, 50, 30, 10, -10, -30, -50};
    for (int i = 0; i < 16; ++i) assert(out[i * 2] == uint8_t(sr[i % 8]) && out[i * 2 + 1] == uint8_t(sg[i % 8]));
    uint8_t single[16];
    rgtc::decode(block, 1, true, single);
    for (int i = 0; i < 16; ++i) assert(single[i] == out[i * 2]);
}
