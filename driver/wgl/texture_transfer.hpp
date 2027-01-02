#pragma once

#include <stdint.h>

#include "protocol.hpp"

namespace pntgl {

inline uint32_t texture_pixel_bytes(GLenum format, GLenum type)
{
    if (format == GL_DEPTH_STENCIL) {
        if (type == GL_UNSIGNED_INT_24_8) return 4;
        if (type == GL_FLOAT_32_UNSIGNED_INT_24_8_REV) return 8;
        return 0;
    }
    uint32_t channels;
    switch (format) {
    case GL_RED: case GL_GREEN: case GL_BLUE: case GL_ALPHA:
    case GL_RED_INTEGER: case GL_GREEN_INTEGER: case GL_BLUE_INTEGER:
    case GL_DEPTH_COMPONENT: case GL_STENCIL_INDEX: case GL_LUMINANCE:
        channels = 1;
        break;
    case GL_RG: case GL_RG_INTEGER: case GL_LUMINANCE_ALPHA:
        channels = 2;
        break;
    case GL_RGB: case GL_BGR: case GL_RGB_INTEGER: case GL_BGR_INTEGER:
        channels = 3;
        break;
    case GL_RGBA: case GL_BGRA: case GL_RGBA_INTEGER: case GL_BGRA_INTEGER:
        channels = 4;
        break;
    default: return 0;
    }
    switch (type) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return channels;
    case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: return 2 * channels;
    case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: return 4 * channels;
    case GL_UNSIGNED_BYTE_3_3_2: case GL_UNSIGNED_BYTE_2_3_3_REV: return channels == 3 ? 1 : 0;
    case GL_UNSIGNED_SHORT_5_6_5: case GL_UNSIGNED_SHORT_5_6_5_REV: return channels == 3 ? 2 : 0;
    case GL_UNSIGNED_INT_10F_11F_11F_REV: case GL_UNSIGNED_INT_5_9_9_9_REV: return channels == 3 ? 4 : 0;
    case GL_UNSIGNED_SHORT_4_4_4_4: case GL_UNSIGNED_SHORT_4_4_4_4_REV:
    case GL_UNSIGNED_SHORT_5_5_5_1: case GL_UNSIGNED_SHORT_1_5_5_5_REV:
        return channels == 4 ? 2 : 0;
    case GL_UNSIGNED_INT_8_8_8_8: case GL_UNSIGNED_INT_8_8_8_8_REV:
    case GL_UNSIGNED_INT_10_10_10_2: case GL_UNSIGNED_INT_2_10_10_10_REV:
        return channels == 4 ? 4 : 0;
    default: return 0;
    }
}

template<class Query>
UnpackLayout texture_unpack_layout(Query query, bool layered)
{
    const auto get = [&](GLenum name) {
        GLint value = 0;
        query(name, &value);
        return static_cast<uint32_t>(value);
    };
    return {get(GL_UNPACK_ROW_LENGTH), layered ? get(GL_UNPACK_IMAGE_HEIGHT) : 0, get(GL_UNPACK_ALIGNMENT),
            get(GL_UNPACK_SKIP_PIXELS), get(GL_UNPACK_SKIP_ROWS), layered ? get(GL_UNPACK_SKIP_IMAGES) : 0};
}

inline bool bitmap_span(uint32_t width, uint32_t height, const UnpackLayout& layout, uint32_t& size)
{
    size = 0;
    if (!width || !height) return true;
    const uint64_t alignment = layout.alignment;
    if (alignment != 1 && alignment != 2 && alignment != 4 && alignment != 8) return false;
    const uint64_t row = (uint64_t(layout.row_length ? layout.row_length : width) + 7) / 8;
    const uint64_t stride = (row + alignment - 1) & ~(alignment - 1);
    const uint64_t preceding = uint64_t(height - 1) + layout.skip_rows;
    const uint64_t bytes = (uint64_t(layout.skip_pixels) + width + 7) / 8;
    if (preceding > kTransferBytes / stride || bytes > kTransferBytes - preceding * stride) return false;
    size = static_cast<uint32_t>(preceding * stride + bytes);
    return true;
}

}  // namespace pntgl
