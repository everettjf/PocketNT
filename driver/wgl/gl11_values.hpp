#pragma once

#include <cstdint>

namespace pntgl {
enum class Vector : uint32_t {
#define GL11_ENTRY(name) name,
#include "gl11_vectors.inc"
};

constexpr uint32_t read_pixel_size(GLenum format, GLenum type)
{
    if (format == GL_RGBA_INTEGER && (type == GL_INT || type == GL_UNSIGNED_INT)) return 16;
    if (((format == GL_RGBA || format == GL_BGRA) && type == GL_UNSIGNED_BYTE) ||
        (format == GL_DEPTH_COMPONENT && type == GL_FLOAT) ||
        (format == GL_DEPTH_STENCIL && type == GL_UNSIGNED_INT_24_8)) return 4;
    return 0;
}

constexpr uint32_t light_size(GLenum pname)
{
    switch (pname) {
    case GL_DIFFUSE: case GL_AMBIENT: case GL_SPECULAR: case GL_POSITION: return 4;
    case GL_SPOT_DIRECTION: return 3;
    default: return 1;
    }
}

constexpr uint32_t material_size(GLenum pname)
{
    switch (pname) {
    case GL_DIFFUSE: case GL_AMBIENT: case GL_SPECULAR:
    case GL_EMISSION: case GL_AMBIENT_AND_DIFFUSE: return 4;
    case GL_COLOR_INDEXES: return 3;
    default: return 1;
    }
}

constexpr uint32_t texgen_size(GLenum pname)
{
    return pname == GL_EYE_PLANE || pname == GL_OBJECT_PLANE ? 4 : 1;
}

constexpr uint32_t list_name_bytes(GLenum type)
{
    switch (type) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_2_BYTES: return 2;
    case GL_3_BYTES: return 3;
    case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: case GL_4_BYTES: return 4;
    default: return 0;
    }
}

constexpr uint32_t map2_components(GLenum target)
{
    switch (target) {
    case GL_MAP2_INDEX: case GL_MAP2_TEXTURE_COORD_1: return 1;
    case GL_MAP2_TEXTURE_COORD_2: return 2;
    case GL_MAP2_NORMAL: case GL_MAP2_VERTEX_3: case GL_MAP2_TEXTURE_COORD_3: return 3;
    case GL_MAP2_COLOR_4: case GL_MAP2_VERTEX_4: case GL_MAP2_TEXTURE_COORD_4: return 4;
    default: return 0;
    }
}

// These state queries produce a variable-length list, not a single integer.
constexpr GLenum size_query(GLenum name)
{
    switch (name) {
    case GL_COMPRESSED_TEXTURE_FORMATS: return GL_NUM_COMPRESSED_TEXTURE_FORMATS;
    case GL_PROGRAM_BINARY_FORMATS: return GL_NUM_PROGRAM_BINARY_FORMATS;
    case GL_SHADER_BINARY_FORMATS: return GL_NUM_SHADER_BINARY_FORMATS;
    default: return 0;
    }
}
} // namespace pntgl
