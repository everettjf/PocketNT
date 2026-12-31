// clang++ -std=c++20 -O2 tests/bptc.cpp driver/gpu/bptc.cpp -o "$TMPDIR/test-bptc" && "$TMPDIR/test-bptc"
#include "../driver/gpu/bptc.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

// The same ascending RGB565 endpoints give cutout in BC1 but four colours in BC2 and BC3.
static void colours() {
    uint8_t block[16] = {0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE,
                         0x0F, 0x04, 0x00, 0xF8, 0xE4, 0xE4, 0xE4, 0xE4};
    constexpr uint8_t cutout[4][3] = {{0, 130, 123}, {255, 0, 0}, {127, 65, 61}, {0, 0, 0}};
    constexpr uint8_t four[4][3] = {{0, 130, 123}, {255, 0, 0}, {85, 87, 82}, {170, 43, 41}};
    uint8_t rgba[16][4];
    for (int which = 1; which <= 3; ++which) {
        if (which == 3) {
            std::fill_n(block, 8, 0);
            block[0] = 201;
        }
        bptc::decode_bc123(which == 1 ? block + 8 : block, which, rgba);
        for (int t = 0; t < 16; ++t) {
            const int index = t % 4;
            const uint8_t* rgb = which == 1 ? cutout[index] : four[index];
            const int alpha = which == 1 ? (index == 3 ? 0 : 255) : which == 2 ? 17 * t : 201;
            if (!std::equal(rgb, rgb + 3, rgba[t]) || rgba[t][3] != alpha) {
                std::fprintf(stderr, "BC%d colour mismatch at texel %d\n", which, t);
                std::exit(1);
            }
        }
    }
}

// All pairs of endpoints, all eight indices, including the SNORM clamp of -128 to -127.
static void channels(bool sign) {
    uint8_t block[16] = {};
    for (int i = 0; i < 16; ++i) {
        int bit = 3 * i;
        block[2 + bit / 8] |= uint8_t((i & 7) << (bit % 8));
        if (bit % 8 > 5) block[3 + bit / 8] |= uint8_t((i & 7) >> (8 - bit % 8));
    }
    for (int i = 0; i < 8; ++i) block[i + 8] = ~block[i];
    for (int pair = 0; pair < 65536; ++pair) {
        block[0] = block[9] = uint8_t(pair);
        block[1] = block[8] = uint8_t(pair >> 8);
        auto endpoint = [sign](uint8_t v) { return sign && v >= 128 ? std::max(-127, int(v) - 256) : int(v); };
        int a = endpoint(block[0]), b = endpoint(block[1]), n = a > b ? 7 : 5;
        uint8_t r[16], rg[32], split[32], strided[64], rgba[16][4];
        std::fill_n(strided, 64, 0xA5);
        bptc::decode_bc4(block, sign, r, 1);
        bptc::decode_bc4(block, sign, split, 2);
        bptc::decode_bc4(block + 8, sign, split + 1, 2);
        bptc::decode_bc4(block, sign, strided + 3, 4);
        bptc::decode_bc5(block, sign, rg);
        if (!sign) bptc::decode_bc123(block, 3, rgba);
        for (int t = 0; t < 16; ++t) {
            int k = t % 8;
            int sum = (n + 1 - k) * a + (k - 1) * b;
            int rounded = (std::abs(sum) + n / 2) / n;
            int v = k == 0 ? a : k == 1 ? b : k <= n ? (sum < 0 ? -rounded : rounded)
                    : k == 6 ? (sign ? -127 : 0) : (sign ? 127 : 255);
            const uint8_t* pixel = strided + 4 * t;
            if (r[t] != uint8_t(v) || rg[2 * t] != r[t] || rg[2 * t] != split[2 * t] || rg[2 * t + 1] != split[2 * t + 1] ||
                pixel[0] != 0xA5 || pixel[1] != 0xA5 || pixel[2] != 0xA5 || pixel[3] != r[t] || (!sign && rgba[t][3] != r[t])) {
                std::fprintf(stderr, "Channel mismatch at pair %04x, signed %d, texel %d\n", pair, sign, t);
                std::exit(1);
            }
        }
    }
}

// Checksums from the original scalar decoder. Cycle through every mode, including reserved codes.
static uint64_t checksum(int format) {
    uint32_t seed = 77;
    uint64_t hash = 14695981039346656037ull;
    auto add = [&](uint8_t v) { hash = (hash ^ v) * 1099511628211ull; };
    for (int i = 0; i < 8192; ++i) {
        uint8_t bytes[17], *p = bytes + (i & 1);
        for (int j = 0; j < 16; ++j) {
            seed = seed * 1664525 + 1013904223;
            p[j] = uint8_t(seed >> 24);
        }
        if (format == 6 || format == -6) {
            constexpr int modes[] = {0, 1, 2, 6, 10, 14, 18, 22, 26, 30, 3, 7, 11, 15, 19, 23, 27, 31};
            int mode = modes[i % 18];
            p[0] = (p[0] & (mode < 2 ? 252 : 224)) | mode;
            uint16_t out[16][4];
            bptc::decode_bc6h(p, format < 0, out);
            for (auto& pixel : out)
                for (auto v : pixel) add(uint8_t(v)), add(uint8_t(v >> 8));
        } else {
            uint8_t out[16][4];
            if (format == 7) {
                p[0] = uint8_t((p[0] | 1) << (i % 9));
                bptc::decode_bc7(p, out);
            } else bptc::decode_bc123(p, format, out);
            for (auto& pixel : out)
                for (auto v : pixel) add(v);
        }
    }
    return hash;
}

int main() {
    colours();
    channels(false);
    channels(true);
    constexpr struct { int format; uint64_t expected; } cases[] = {
        {1, 0xb558b1436c46970eull},
        {2, 0x7335f52f3255d402ull},
        {3, 0x8acbfb08cf70d1a9ull},
        {6, 0x92edd4ba148bda7full},
        {-6, 0x2836c02a21e49fb9ull},
        {7, 0x80dd95c26c514462ull},
    };
    for (auto [format, expected] : cases) {
        if (checksum(format) != expected) {
            std::fprintf(stderr, "BC%d%s checksum mismatch\n", std::abs(format), format < 0 ? " signed" : "");
            return 1;
        }
    }
    std::puts("BC1-7 regression passed");
}
