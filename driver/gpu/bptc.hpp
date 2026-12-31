// Blocks to texels, for GPUs without them. After the Khronos Data Format Specification: BC1 to BC3 are
// "S3TC compressed texture image formats", BC4 and BC5 "RGTC", BC6H and BC7 "BPTC".
#pragma once
#include <cstdint>

namespace bptc {
// One 4x4 block in row-major order. Input may be unaligned. RGBA8 stays in the source colour space.
void decode_bc7(const uint8_t block[16], uint8_t out[16][4]);
void decode_bc6h(const uint8_t block[16], bool is_signed, uint16_t out[16][4]);  // half floats
void decode_bc123(const uint8_t* block, int which, uint8_t out[16][4]);  // 1 (8 bytes), 2 or 3 (16 bytes)
void decode_bc4(const uint8_t block[8], bool is_signed, uint8_t* out, int step);  // only out[t * step] is written
void decode_bc5(const uint8_t block[16], bool is_signed, uint8_t* out);  // 32 bytes, interleaved RG pairs
}
