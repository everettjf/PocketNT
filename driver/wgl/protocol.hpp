#pragma once

#include <stdint.h>
#include <string.h>

namespace pntgl {

constexpr uint32_t kMagic = 0x4C474E50;  // PNGL
constexpr uint32_t kLowAddress = 1;  // mapped buffers must fit a 32-bit guest pointer
constexpr uint32_t kTransferBytes = 64u << 20;
constexpr uint32_t kMaxSide = 4096;
constexpr uint32_t kContextDebug = 0x1;
constexpr uint32_t kContextForwardCompatible = 0x2;
constexpr uint32_t kSamplerObjects = 0x1;  // Bind reply feature bits.
constexpr uint32_t kTimerQueries = 0x2;
constexpr uint32_t kAdvancedBlend = 0x4;
constexpr uint32_t kDualBlend = 0x8;
constexpr uint32_t kInstancing = 0x10;
constexpr uint32_t kSyncObjects = 0x20;
constexpr uint32_t kBufferMapping = 0x40;
constexpr uint32_t kUnsignedUniforms = 0x80;
constexpr uint32_t kBufferTextures = 0x100;
constexpr uint32_t kLayeredFramebuffer = 0x200;
constexpr uint32_t kIndexedState = 0x400;
constexpr uint32_t kTransformFeedback = 0x800;
constexpr uint32_t kPackedVertexAttrib = 0x1000;
constexpr uint32_t kQueryObjects = 0x2000;
constexpr uint32_t kClientWaitSliceNs = 50'000'000;

enum class Op : uint32_t {
    Create,  // major, minor, core profile, context flags
    Bind, Destroy,
    GetString, GetError, Viewport, ClearColor, Clear, DrawArrays, ReadPixels,
    CreateShader, ShaderSource, CompileShader, GetShaderiv, DeleteShader,
    CreateProgram, AttachShader, LinkProgram, GetProgramiv, UseProgram, DeleteProgram,
    GenVertexArrays, BindVertexArray, DeleteVertexArrays,
    GenBuffers, BindBuffer, BufferData, DeleteBuffers,
    VertexAttribPointer, EnableVertexAttribArray, GetAttribLocation,
    Finish, Present,
    GetIntegerv, Enable, Disable, IsEnabled, Scissor, PolygonMode,
    BlendEquationSeparate, BlendFuncSeparate,
    ActiveTexture, GenTextures, BindTexture, DeleteTextures, TexParameteri,
    TexImage2D, TexSubImage2D, PixelStorei,
    DrawElementsBaseVertex, BufferSubData, DisableVertexAttribArray,
    GetUniformLocation, Uniform1i, UniformMatrix4fv,
    DetachShader, IsProgram, GetShaderInfoLog, GetProgramInfoLog,
    PresentWindow,  // Win32k only: HDC low/high words, source width/height
    GenFramebuffers, BindFramebuffer, DeleteFramebuffers, IsFramebuffer, CheckFramebufferStatus,
    FramebufferTexture2D, FramebufferRenderbuffer, GetFramebufferAttachmentParameteriv, BlitFramebuffer,
    GenRenderbuffers, BindRenderbuffer, DeleteRenderbuffers, IsRenderbuffer, RenderbufferStorage,
    RenderbufferStorageMultisample, GetRenderbufferParameteriv,
    GenerateMipmap, DrawBuffers, DrawBuffer, ReadBuffer,
    ClearDepth, DepthFunc, DepthMask, ClearStencil, StencilFunc, StencilMask, StencilOp,
    TexImage2DMultisample, SampleMaski,
    Begin, End, Vertex3f, Normal3f, Color4f, ShadeModel, MatrixMode, LoadIdentity, PushMatrix, PopMatrix,
    Translatef, Rotatef, Projection, Lightfv, Materialfv, GenLists, NewList, EndList, CallList, DeleteLists,
    ShareLists, UniformFloats,  // uniform location, vector width; values in the transfer buffer
    GetFloatv, LineWidth, PointSize, RasterPos2i, Rectf, TexCoord2f, TexEnvf, DrawPixels,
    EnableClientArray, SetClientArray, DrawClientArrays, FramebufferTexture1D, FramebufferTexture3D,
    IsShader,
    ClientElementState, ReadElementIndices, DrawClientElements,
    PushAttrib, PopAttrib, TexEnvi, GetTexEnviv,
    GenSamplers, DeleteSamplers, IsSampler, BindSampler, SetSamplerParameter, GetSamplerParameter,
    GenQueries, DeleteQueries, IsQuery, BeginQuery, EndQuery, QueryCounter, GetQuery, GetQueryObject, GetInteger64v,
    BlendEquation, BlendBarrier,
    BlendColor, BindFragDataLocation, BindFragDataLocationIndexed, GetFragDataLocation, GetFragDataIndex, ColorMask,
    DrawArraysInstanced, DrawElementsInstancedBaseVertex, VertexAttribDivisor, GetVertexAttrib,
    VertexAttrib4f, BindAttribLocation, UniformInts, CullFace, FrontFace, TexParameteriv,
    GL11Commands,  // Ordered, typed scalar commands in the transfer buffer.
    GL11Vector, GetBooleanv, GetDoublev,
    TexImage3D, TexSubImage3D, FramebufferTextureLayer,
    GetUniformBlockIndex, UniformBlockBinding, BindBufferBase, BindBufferRange,
    FenceSync, IsSync, DeleteSync,
    ClientWaitSync, ContinueClientWaitSync, // sync ID, flags, slice in ns, more slices allowed
    WaitSync, GetSynciv, // GetSynciv reply value encodes number of results plus one, or zero on error
    ClearBufferfv, ClearBufferiv, ClearBufferuiv, ClearBufferfi,
    GetTexImage, ReadPixelsPacked, GetBufferSubData,
    MapBufferRange, MapBuffer, FlushMappedBufferRange, UnmapBuffer,
    GetBufferPointerv, GetBufferParameteriv, GetBufferParameteri64v,
    VertexAttribIPointer,
    UniformUnsignedInts, // location, width, inline flag, up to four scalar components
    GetUnpackLayout, // include image height and skipped images for a 3D transfer
    TexBuffer,
    GetAttachedShaders, // program; reply value is the attached names written plus one, or zero on error
    GetActiveUniform, // program, index; reply is the metadata followed by the terminated name
    CallLists, Bitmap, Map2, SelectBuffer, FeedbackBuffer, RenderMode, FontBitmapList,
    FramebufferTexture, EnableIndexed, IsEnabledIndexed,
    TransformFeedbackVaryings, BeginTransformFeedback, EndTransformFeedback,
    VertexAttribP3ui, VertexAttrib4Nubv,
};

struct EvaluatorDomain { double u1, u2, v1, v2; };

struct ActiveUniform {
    int32_t array_size;
    uint32_t type;
};

enum class QueryValue : uint32_t { Int, UnsignedInt, Int64, UnsignedInt64 };

enum class VertexAttribValue : uint32_t { Int, Float, Double };
enum class SamplerValue : uint32_t { Int, Float, SignedInteger, UnsignedInteger };

constexpr uint32_t sampler_parameter_bytes(uint32_t name)
{
    return (name == 0x1004 ? 4 : 1) * sizeof(uint32_t);  // GL_TEXTURE_BORDER_COLOR has four components.
}

constexpr uint32_t texture_parameter_bytes(uint32_t name)
{
    return name == 0x8E46 ? 4 * sizeof(uint32_t) : sampler_parameter_bytes(name);  // GL_TEXTURE_SWIZZLE_RGBA
}

// Only fixed-size values cross the host socket. Variable-length data goes
// through a shared transfer buffer owned by the kernel and renderer.
template<unsigned ArgCount>
struct RequestPacket {
    Op op;
    uint32_t context;
    uint32_t input_size;
    uint32_t output_capacity;
    uint32_t args[ArgCount];
};

using Request = RequestPacket<10>;

struct Reply {
    uint32_t ok;
    uint32_t value;
    uint32_t output_size;
};

// The eight rectangle coordinates use all fixed arguments in a blit request.
struct BlitMode { uint32_t mask, filter; };

enum class ClientArray : uint32_t { Vertex, Color, Normal, TexCoord, Count };

struct ClientStream {
    ClientArray array;
    uint32_t components, type, offset;
};

inline uint32_t client_element_bytes(ClientArray array, uint32_t components, uint32_t type)
{
    // OpenGL scalar enums. Each legacy array accepts a different subset.
    if (array >= ClientArray::Count || components > 4 || !components) return 0;
    if ((array == ClientArray::Vertex && components < 2) ||
        (array == ClientArray::Color && components < 3) ||
        (array == ClientArray::Normal && components != 3)) return 0;
    switch (type) {
    case 0x1400: return (array == ClientArray::Color || array == ClientArray::Normal) ? components : 0;
    case 0x1401: return array == ClientArray::Color ? components : 0;
    case 0x1402: return 2 * components;
    case 0x1403: return array == ClientArray::Color ? 2 * components : 0;
    case 0x1404: case 0x1406: return 4 * components;
    case 0x1405: return array == ClientArray::Color ? 4 * components : 0;
    case 0x140a: return 8 * components;
    default: return 0;
    }
}

inline uint32_t client_index_bytes(uint32_t type)
{
    switch (type) {
    case 0x1401: return 1;  // GL_UNSIGNED_BYTE
    case 0x1403: return 2;  // GL_UNSIGNED_SHORT
    case 0x1405: return 4;  // GL_UNSIGNED_INT
    default: return 0;
    }
}

inline uint32_t client_index(const char* data, uint32_t bytes)
{
    uint32_t index = 0;
    memcpy(&index, data, bytes);
    return index;
}

// Both bridge endpoints consume indices from little-endian OpenGL clients.
inline bool client_vertex_end(const char* indices, uint32_t count, uint32_t bytes,
                              int32_t base, uint64_t restart, uint64_t& end)
{
    end = 0;
    for (uint32_t i = 0; i < count; ++i, indices += bytes) {
        const uint32_t index = client_index(indices, bytes);
        if (index == restart) continue;
        const int64_t sum = int64_t(index) + base;
        if (sum < 0) return false;
        const uint64_t next = uint64_t(static_cast<uint32_t>(sum)) + 1;
        if (next > end) end = next;
    }
    return true;
}

template<class Command>
struct EscapePacket {
    uint32_t magic;
    uint32_t flags;
    Command request;
    uint64_t input;   // guest addresses, used only by the kernel
    uint64_t output;
    Reply reply;
    uint32_t pad;
};

using LegacyEscape = EscapePacket<RequestPacket<8>>;
using Escape = EscapePacket<Request>;

static_assert(sizeof(Request) == 56);
static_assert(sizeof(Reply) == 12);
static_assert(sizeof(LegacyEscape) == 88);
static_assert(sizeof(Escape) == 96);

struct UnpackLayout {
    uint32_t row_length = 0, image_height = 0, alignment = 4;
    uint32_t skip_pixels = 0, skip_rows = 0, skip_images = 0;
};

// Packed downloads return tightly packed pixels followed by the client's
// layout at the end of the shared mapping. Padding stays in guest memory.
struct PixelRows {
    uint32_t row_bytes, rows, images;
    uint32_t offset, row_stride, image_stride;
};

constexpr uint32_t kTransferMappingBytes = kTransferBytes + sizeof(PixelRows);

// The guest only maps the staging area. Command payloads and replies stay in
// the original transfer mapping. The file offset must be page-aligned.
constexpr uint32_t kBufferMapFileOffset = kTransferBytes + (64u << 10);
constexpr uint32_t kBufferMapBytes = 128u << 20;

inline bool image_span(uint32_t width, uint32_t height, uint32_t depth, uint32_t pixel_bytes,
                       const UnpackLayout& layout, uint32_t& size, PixelRows* rows = nullptr)
{
    const auto alignment = layout.alignment;
    if (width > kMaxSide || height > kMaxSide || depth > kMaxSide || pixel_bytes < 1 || pixel_bytes > 16 ||
        (alignment != 1 && alignment != 2 && alignment != 4 && alignment != 8)) return false;
    if (!width || !height || !depth) {
        size = 0;
        if (rows) *rows = {};
        return true;
    }
    const uint64_t bytes = uint64_t(layout.row_length ? layout.row_length : width) * pixel_bytes;
    const uint64_t stride = (bytes + alignment - 1) & ~uint64_t(alignment - 1);
    const uint64_t image_rows = layout.image_height ? layout.image_height : height;
    const uint64_t preceding_images = uint64_t(depth - 1) + layout.skip_images;
    const uint64_t preceding_rows = uint64_t(height - 1) + layout.skip_rows;
    const uint64_t row_limit = kTransferBytes / stride;
    if (preceding_rows > row_limit || preceding_images > (row_limit - preceding_rows) / image_rows) return false;
    const uint64_t total = stride * (preceding_images * image_rows + preceding_rows) +
                           (uint64_t(width) + layout.skip_pixels) * pixel_bytes;
    if (total > kTransferBytes) return false;
    size = static_cast<uint32_t>(total);
    if (rows) {
        const uint64_t offset = stride * (uint64_t(layout.skip_images) * image_rows + layout.skip_rows) +
                                uint64_t(layout.skip_pixels) * pixel_bytes;
        *rows = {width * pixel_bytes, height, depth, static_cast<uint32_t>(offset),
                 height > 1 ? static_cast<uint32_t>(stride) : 0,
                 depth > 1 ? static_cast<uint32_t>(stride * image_rows) : 0};
    }
    return true;
}

inline bool pixel_span(uint32_t width, uint32_t height, uint32_t channels,
                       uint32_t row_length, uint32_t alignment, uint32_t& size)
{
    return channels <= 4 && image_span(width, height, 1, channels, {row_length, 0, alignment}, size);
}

} // namespace pntgl
