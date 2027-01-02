#include "opengl_renderer.hpp"

#include "protocol.hpp"
#include "gl11_commands.hpp"
#include "opengl_egl.hpp"

#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include "gl11_values.hpp"
#include "texture_transfer.hpp"
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <unordered_map>
#include <utility>

namespace {
using namespace pntgl;
using pntgl::Egl;

struct OpenGL {
    const Egl& egl;
#define GL_ENTRY(name) decltype(&gl##name) name = reinterpret_cast<decltype(name)>(egl.get_proc("gl" #name))
    GL_ENTRY(GetString);
    GL_ENTRY(GetStringi);
    GL_ENTRY(GetError);
    GL_ENTRY(GetIntegerv);
    GL_ENTRY(GetInteger64v);
    GL_ENTRY(GetFloatv);
    GL_ENTRY(CallLists);
    GL_ENTRY(Bitmap);
    GL_ENTRY(Map2f);
    GL_ENTRY(Map2d);
    GL_ENTRY(SelectBuffer);
    GL_ENTRY(FeedbackBuffer);
    GL_ENTRY(RenderMode);
    GL_ENTRY(Viewport);
    GL_ENTRY(ClearColor);
    GL_ENTRY(ColorMask);
    GL_ENTRY(Clear);
    GL_ENTRY(ClearBufferfv);
    GL_ENTRY(ClearBufferiv);
    GL_ENTRY(ClearBufferuiv);
    GL_ENTRY(ClearBufferfi);
    GL_ENTRY(ClearDepth);
    GL_ENTRY(DepthFunc);
    GL_ENTRY(DepthMask);
    GL_ENTRY(CullFace);
    GL_ENTRY(FrontFace);
    GL_ENTRY(ClearStencil);
    GL_ENTRY(StencilFunc);
    GL_ENTRY(StencilMask);
    GL_ENTRY(StencilOp);
    GL_ENTRY(DrawArrays);
    GL_ENTRY(DrawElementsBaseVertex);
    GL_ENTRY(DrawArraysInstanced);
    GL_ENTRY(DrawElementsInstancedBaseVertex);
    GL_ENTRY(ReadPixels);
    GL_ENTRY(ReadnPixelsARB);
    GL_ENTRY(GetnTexImageARB);
    GL_ENTRY(Enable);
    GL_ENTRY(Disable);
    GL_ENTRY(IsEnabled);
    GL_ENTRY(Scissor);
    GL_ENTRY(PolygonMode);
    GL_ENTRY(BlendEquation);
    GL_ENTRY(BlendEquationSeparate);
    GL_ENTRY(BlendFuncSeparate);
    GL_ENTRY(BlendBarrierKHR);
    GL_ENTRY(BlendColor);
    GL_ENTRY(ActiveTexture);
    GL_ENTRY(GenTextures);
    GL_ENTRY(BindTexture);
    GL_ENTRY(DeleteTextures);
    GL_ENTRY(TexParameteri);
    GL_ENTRY(GenSamplers);
    GL_ENTRY(DeleteSamplers);
    GL_ENTRY(IsSampler);
    GL_ENTRY(BindSampler);
    GL_ENTRY(SamplerParameteriv);
    GL_ENTRY(SamplerParameterfv);
    GL_ENTRY(SamplerParameterIiv);
    GL_ENTRY(SamplerParameterIuiv);
    GL_ENTRY(GetSamplerParameteriv);
    GL_ENTRY(GetSamplerParameterfv);
    GL_ENTRY(GetSamplerParameterIiv);
    GL_ENTRY(GetSamplerParameterIuiv);
    GL_ENTRY(GenQueries);
    GL_ENTRY(DeleteQueries);
    GL_ENTRY(IsQuery);
    GL_ENTRY(BeginQuery);
    GL_ENTRY(EndQuery);
    GL_ENTRY(QueryCounter);
    GL_ENTRY(GetQueryiv);
    GL_ENTRY(GetQueryObjectiv);
    GL_ENTRY(GetQueryObjectuiv);
    GL_ENTRY(GetQueryObjecti64v);
    GL_ENTRY(GetQueryObjectui64v);
    GL_ENTRY(TexImage2D);
    GL_ENTRY(TexSubImage2D);
    GL_ENTRY(TexImage3D);
    GL_ENTRY(TexSubImage3D);
    GL_ENTRY(TexBuffer);
    GL_ENTRY(TexImage2DMultisample);
    GL_ENTRY(SampleMaski);
    GL_ENTRY(PixelStorei);
    GL_ENTRY(GenFramebuffers);
    GL_ENTRY(BindFramebuffer);
    GL_ENTRY(DeleteFramebuffers);
    GL_ENTRY(IsFramebuffer);
    GL_ENTRY(CheckFramebufferStatus);
    GL_ENTRY(FramebufferTexture2D);
    GL_ENTRY(FramebufferTexture1D);
    GL_ENTRY(FramebufferTexture3D);
    GL_ENTRY(FramebufferTextureLayer);
    GL_ENTRY(FramebufferTexture);
    GL_ENTRY(FramebufferRenderbuffer);
    GL_ENTRY(GetFramebufferAttachmentParameteriv);
    GL_ENTRY(BlitFramebuffer);
    GL_ENTRY(GenRenderbuffers);
    GL_ENTRY(BindRenderbuffer);
    GL_ENTRY(DeleteRenderbuffers);
    GL_ENTRY(IsRenderbuffer);
    GL_ENTRY(RenderbufferStorage);
    GL_ENTRY(RenderbufferStorageMultisample);
    GL_ENTRY(GetRenderbufferParameteriv);
    GL_ENTRY(GenerateMipmap);
    GL_ENTRY(DrawBuffers);
    GL_ENTRY(DrawBuffer);
    GL_ENTRY(ReadBuffer);
    GL_ENTRY(CreateShader);
    GL_ENTRY(ShaderSource);
    GL_ENTRY(CompileShader);
    GL_ENTRY(GetShaderiv);
    GL_ENTRY(GetShaderInfoLog);
    GL_ENTRY(DeleteShader);
    GL_ENTRY(IsShader);
    GL_ENTRY(CreateProgram);
    GL_ENTRY(AttachShader);
    GL_ENTRY(DetachShader);
    GL_ENTRY(LinkProgram);
    GL_ENTRY(GetProgramiv);
    GL_ENTRY(GetProgramInfoLog);
    GL_ENTRY(GetAttachedShaders);
    GL_ENTRY(GetActiveUniform);
    GL_ENTRY(IsProgram);
    GL_ENTRY(UseProgram);
    GL_ENTRY(DeleteProgram);
    GL_ENTRY(GenVertexArrays);
    GL_ENTRY(BindVertexArray);
    GL_ENTRY(DeleteVertexArrays);
    GL_ENTRY(GenBuffers);
    GL_ENTRY(BindBuffer);
    GL_ENTRY(BindBufferBase);
    GL_ENTRY(BindBufferRange);
    GL_ENTRY(TransformFeedbackVaryings);
    GL_ENTRY(BeginTransformFeedback);
    GL_ENTRY(EndTransformFeedback);
    GL_ENTRY(BufferData);
    GL_ENTRY(BufferSubData);
    GL_ENTRY(MapBufferRange);
    GL_ENTRY(FlushMappedBufferRange);
    GL_ENTRY(UnmapBuffer);
    GL_ENTRY(GetBufferPointerv);
    GL_ENTRY(GetNamedBufferPointerv);
    GL_ENTRY(GetBufferParameteri64v);
    GL_ENTRY(IsBuffer);
    GL_ENTRY(GetUniformBlockIndex);
    GL_ENTRY(UniformBlockBinding);
    GL_ENTRY(GetBufferParameteriv);
    GL_ENTRY(GetBufferSubData);
    GL_ENTRY(DeleteBuffers);
    GL_ENTRY(VertexAttribPointer);
    GL_ENTRY(VertexAttribIPointer);
    GL_ENTRY(VertexAttribDivisor);
    GL_ENTRY(VertexAttrib4f);
    GL_ENTRY(VertexAttrib4Nubv);
    GL_ENTRY(VertexAttribP3ui);
    GL_ENTRY(Enablei);
    GL_ENTRY(Disablei);
    GL_ENTRY(IsEnabledi);
    GL_ENTRY(GetVertexAttribiv);
    GL_ENTRY(GetVertexAttribfv);
    GL_ENTRY(GetVertexAttribdv);
    GL_ENTRY(EnableVertexAttribArray);
    GL_ENTRY(DisableVertexAttribArray);
    GL_ENTRY(GetAttribLocation);
    GL_ENTRY(BindAttribLocation);
    GL_ENTRY(GetUniformLocation);
    GL_ENTRY(BindFragDataLocation);
    GL_ENTRY(BindFragDataLocationIndexed);
    GL_ENTRY(GetFragDataLocation);
    GL_ENTRY(GetFragDataIndex);
    GL_ENTRY(Uniform1i);
    GL_ENTRY(Uniform1iv);
    GL_ENTRY(Uniform2iv);
    GL_ENTRY(Uniform3iv);
    GL_ENTRY(Uniform4iv);
    GL_ENTRY(Uniform1uiv);
    GL_ENTRY(Uniform2uiv);
    GL_ENTRY(Uniform3uiv);
    GL_ENTRY(Uniform4uiv);
    GL_ENTRY(Uniform1fv);
    GL_ENTRY(Uniform2fv);
    GL_ENTRY(Uniform3fv);
    GL_ENTRY(Uniform4fv);
    GL_ENTRY(UniformMatrix4fv);
    GL_ENTRY(Finish);
    GL_ENTRY(FenceSync);
    GL_ENTRY(IsSync);
    GL_ENTRY(DeleteSync);
    GL_ENTRY(ClientWaitSync);
    GL_ENTRY(WaitSync);
    GL_ENTRY(GetSynciv);
    GL_ENTRY(ShadeModel);
    GL_ENTRY(MatrixMode);
    GL_ENTRY(LoadIdentity);
    GL_ENTRY(PushMatrix);
    GL_ENTRY(PopMatrix);
    GL_ENTRY(Translatef);
    GL_ENTRY(Rotatef);
    GL_ENTRY(Frustum);
    GL_ENTRY(Ortho);
    GL_ENTRY(GenLists);
    GL_ENTRY(NewList);
    GL_ENTRY(EndList);
    GL_ENTRY(CallList);
    GL_ENTRY(DeleteLists);
    GL_ENTRY(LineWidth);
    GL_ENTRY(PointSize);
    GL_ENTRY(TexEnvf);
    GL_ENTRY(TexEnvi);
    GL_ENTRY(PushAttrib);
    GL_ENTRY(PopAttrib);
    GL_ENTRY(DrawPixels);
    GL_ENTRY(EnableClientState);
    GL_ENTRY(DisableClientState);
    GL_ENTRY(VertexPointer);
    GL_ENTRY(ColorPointer);
    GL_ENTRY(NormalPointer);
    GL_ENTRY(TexCoordPointer);
    GL_ENTRY(PushClientAttrib);
    GL_ENTRY(PopClientAttrib);
#define GL11_ENTRY(name) GL_ENTRY(name);
#include "gl11_commands.inc"
    GL_ENTRY(GetBooleanv);
    GL_ENTRY(GetDoublev);
#define GL11_ENTRY(name) GL_ENTRY(name);
#include "gl11_vectors.inc"
#undef GL_ENTRY

    bool has_fixed_function() const
    {
        return Begin && End && Vertex3f && Normal3f && Color4f && ShadeModel && MatrixMode &&
            LoadIdentity && PushMatrix && PopMatrix && Translatef && Rotatef && Frustum && Ortho &&
            Lightfv && Materialfv && GenLists && NewList && EndList && CallList && DeleteLists;
    }

    bool has_client_arrays() const
    {
        return EnableClientState && DisableClientState && VertexPointer && ColorPointer && NormalPointer &&
            TexCoordPointer && PushClientAttrib && PopClientAttrib;
    }

    bool has_sampler_objects(int major, int minor) const
    {
        if (!GenSamplers || !DeleteSamplers || !IsSampler || !BindSampler || !SamplerParameteriv || !SamplerParameterfv ||
            !SamplerParameterIiv || !SamplerParameterIuiv || !GetSamplerParameteriv || !GetSamplerParameterfv ||
            !GetSamplerParameterIiv || !GetSamplerParameterIuiv) return false;
        if (major > 3 || (major == 3 && minor >= 3)) return true;
        return has_extension(major, "GL_ARB_sampler_objects");
    }

    bool has_timer_queries(int major, int minor) const
    {
        return has_query_objects() && QueryCounter && GetQueryObjecti64v && GetQueryObjectui64v && GetInteger64v &&
            (major > 3 || (major == 3 && minor >= 3) || has_extension(major, "GL_ARB_timer_query"));
    }

    bool has_query_objects() const
    {
        return GenQueries && DeleteQueries && IsQuery && BeginQuery && EndQuery && GetQueryiv &&
            GetQueryObjectiv && GetQueryObjectuiv;
    }

    bool has_extension(int major, const char* extension) const
    {
        if (major < 3) {
            const auto* names = reinterpret_cast<const char*>(GetString(GL_EXTENSIONS));
            return names && std::strstr(names, extension);
        }
        if (!GetStringi) return false;
        GLint count = 0;
        GetIntegerv(GL_NUM_EXTENSIONS, &count);
        for (GLint i = 0; i < count; ++i) {
            const auto* name = reinterpret_cast<const char*>(GetStringi(GL_EXTENSIONS, i));
            if (name && std::strcmp(name, extension) == 0) return true;
        }
        return false;
    }
};

struct SyncObject {
    GLsync native;
    uint32_t waiters = 0;
    bool deleted = false;
};

struct BufferMapping {
    uint32_t allocation, start, length;
    GLbitfield access;
};

struct SharedObjects {
    std::unordered_map<uint32_t, SyncObject> syncs;
    std::unordered_map<void*, BufferMapping> mappings;
};

struct Context {
    struct ArrayState {
        bool enabled = false, buffer_backed = false;
    };

    EGLContext egl = EGL_NO_CONTEXT;
    EGLSurface pbuffer = EGL_NO_SURFACE;
    uint32_t width = 0, height = 0;
    GLint default_read_buffer = GL_BACK;
    GLenum pending_error = GL_NO_ERROR;
    std::shared_ptr<SharedObjects> shared;
    uint32_t waiting_sync = 0;
    uint32_t map_alignment = 64;
    bool has_shared_objects = false;
    bool core = false;
    bool sampler_objects = false;
    bool timer_queries = false;
    bool query_objects = false;
    bool advanced_blend = false;
    bool dual_blend = false;
    bool instancing = false;
    bool sync_objects = false;
    bool buffer_textures = false;
    bool layered_framebuffer = false;
    bool indexed_state = false;
    bool transform_feedback = false;
    bool packed_vertex_attrib = false;
    bool restart_supported = false, fixed_restart_supported = false;
    std::array<ArrayState, static_cast<size_t>(ClientArray::Count)> arrays{};
    GLuint client_buffer = 0;
    std::unique_ptr<GLuint[]> selection;
    std::unique_ptr<GLfloat[]> feedback;
    uint32_t selection_count = 0, feedback_count = 0;
};

class Renderer {
public:
    Renderer(const Egl& egl, void* transfer, void* buffer_maps)
        : egl_(egl), gl_{egl}, transfer_(transfer), buffer_maps_(static_cast<char*>(buffer_maps)) {}

    ~Renderer()
    {
        if (display_ == EGL_NO_DISPLAY) return;
        egl_.make_current(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        current_ = EGL_NO_CONTEXT;
        for (auto& entry : contexts_) destroy(entry.second);
        egl_.terminate(display_);
    }

    bool open()
    {
        display_ = egl_.get_platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        const EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                               EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                               EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE};
        EGLint count = 0;
        return display_ != EGL_NO_DISPLAY && egl_.initialize(display_, nullptr, nullptr) &&
            egl_.bind_api(EGL_OPENGL_API) && egl_.choose_config(display_, attrs, &config_, 1, &count) && count &&
            gl_.GetString && gl_.GetError && gl_.GetIntegerv && gl_.Viewport && gl_.ClearColor && gl_.Clear &&
            gl_.ClearBufferfv && gl_.ClearBufferiv && gl_.ClearBufferuiv && gl_.ClearBufferfi &&
            gl_.DrawArrays && gl_.ReadPixels && gl_.ReadnPixelsARB && gl_.GetnTexImageARB &&
            gl_.CreateShader && gl_.ShaderSource && gl_.CompileShader &&
            gl_.GetShaderiv && gl_.DeleteShader && gl_.IsShader && gl_.CreateProgram && gl_.AttachShader && gl_.LinkProgram &&
            gl_.GetProgramiv && gl_.UseProgram && gl_.DeleteProgram && gl_.GenVertexArrays && gl_.BindVertexArray &&
            gl_.DeleteVertexArrays && gl_.GenBuffers && gl_.BindBuffer && gl_.BindBufferBase && gl_.BindBufferRange &&
            gl_.BufferData && gl_.DeleteBuffers && gl_.GetUniformBlockIndex && gl_.UniformBlockBinding &&
            gl_.VertexAttribPointer && gl_.EnableVertexAttribArray && gl_.GetAttribLocation && gl_.Finish &&
            gl_.DrawElementsBaseVertex && gl_.Enable && gl_.Disable && gl_.IsEnabled && gl_.Scissor &&
            gl_.PolygonMode && gl_.BlendEquationSeparate && gl_.BlendFuncSeparate && gl_.ActiveTexture &&
            gl_.GenTextures && gl_.BindTexture && gl_.DeleteTextures && gl_.TexParameteri && gl_.TexParameteriv &&
            gl_.TexImage2D &&
            gl_.TexSubImage2D && gl_.TexImage3D && gl_.TexSubImage3D && gl_.PixelStorei &&
            gl_.GetShaderInfoLog && gl_.GetProgramInfoLog && gl_.GetAttachedShaders && gl_.GetActiveUniform &&
            gl_.DetachShader && gl_.IsProgram && gl_.BufferSubData && gl_.GetBufferParameteriv &&
            gl_.GetBufferSubData && gl_.DisableVertexAttribArray &&
            gl_.GetUniformLocation && gl_.Uniform1i && gl_.UniformMatrix4fv &&
            gl_.BindAttribLocation && gl_.VertexAttrib4f && gl_.CullFace && gl_.FrontFace &&
            gl_.Uniform1iv && gl_.Uniform2iv && gl_.Uniform3iv && gl_.Uniform4iv &&
            gl_.Uniform1fv && gl_.Uniform2fv && gl_.Uniform3fv && gl_.Uniform4fv && gl_.ClearDepth &&
            gl_.DepthFunc && gl_.DepthMask && gl_.ClearStencil && gl_.StencilFunc && gl_.StencilMask && gl_.StencilOp &&
            gl_.GenFramebuffers && gl_.BindFramebuffer && gl_.DeleteFramebuffers && gl_.IsFramebuffer &&
            gl_.CheckFramebufferStatus && gl_.FramebufferTexture2D && gl_.FramebufferRenderbuffer &&
            gl_.FramebufferTexture1D && gl_.FramebufferTexture3D && gl_.FramebufferTextureLayer && gl_.GetFloatv &&
            gl_.GetFramebufferAttachmentParameteriv && gl_.BlitFramebuffer && gl_.GenRenderbuffers &&
            gl_.BindRenderbuffer && gl_.DeleteRenderbuffers && gl_.IsRenderbuffer && gl_.RenderbufferStorage &&
            gl_.RenderbufferStorageMultisample && gl_.GetRenderbufferParameteriv && gl_.GenerateMipmap &&
            gl_.DrawBuffers && gl_.DrawBuffer && gl_.ReadBuffer && gl_.TexImage2DMultisample && gl_.SampleMaski;
    }

    Reply call(const Request& request)
    {
        const auto& a = request.args;
        if (request.input_size > kTransferBytes || request.output_capacity > kTransferBytes) return {};
        if (request.op >= Op::Begin && request.op <= Op::DeleteLists && !fixed_function_) return {};
        if (request.op == Op::Create) return create(a[0], a[1], a[2] != 0, a[3], request.context);

        auto found = contexts_.find(request.context);
        if (found == contexts_.end()) return {};
        auto& context = found->second;
        if (request.op == Op::Destroy) {
            destroy(context);
            contexts_.erase(found);
            return {1, 0, 0};
        }
        if (request.op == Op::Bind) {
            if (!bind(context, a[0], a[1])) return {};
            finish_client_wait(context);
            return {1, (context.sampler_objects ? kSamplerObjects : 0) |
                       (context.timer_queries ? kTimerQueries : 0) |
                       (context.query_objects ? kQueryObjects : 0) |
                       (context.advanced_blend ? kAdvancedBlend : 0) |
                       (context.dual_blend ? kDualBlend : 0) |
                       (context.instancing ? kInstancing : 0) |
                       (context.sync_objects ? kSyncObjects : 0) |
                       (context.buffer_textures ? kBufferTextures : 0) |
                       (context.layered_framebuffer ? kLayeredFramebuffer : 0) |
                       (context.indexed_state ? kIndexedState : 0) |
                       (context.transform_feedback ? kTransformFeedback : 0) |
                       (context.packed_vertex_attrib ? kPackedVertexAttrib : 0) |
                       (buffer_mapping_ ? kBufferMapping : 0) |
                       (unsigned_uniforms_ ? kUnsignedUniforms : 0), 0};
        }
        if (request.op == Op::ShareLists) return {share_lists(context, a[0]), 0, 0};
        if (request.op >= Op::GenSamplers && request.op <= Op::GetSamplerParameter && !context.sampler_objects) return {};
        if (request.op >= Op::GenQueries && request.op <= Op::GetQueryObject && !context.query_objects) return {};
        if (request.op == Op::QueryCounter && !context.timer_queries) return {};
        if (request.op == Op::GetInteger64v && !context.timer_queries && !context.sync_objects) return {};
        if (request.op >= Op::FenceSync && request.op <= Op::GetSynciv && !context.sync_objects) return {};
        if ((request.op == Op::BlendEquation || request.op == Op::BlendBarrier) && !context.advanced_blend) return {};
        if (request.op >= Op::BlendColor && request.op <= Op::GetFragDataIndex && !context.dual_blend) return {};
        if (request.op >= Op::DrawArraysInstanced && request.op <= Op::GetVertexAttrib && !context.instancing) return {};
        if (!select(context)) return {};

        auto* text = static_cast<char*>(transfer_);
        switch (request.op) {
        case Op::GetString: {
            if (a[0] == GL_EXTENSIONS) {
                if (!request.output_capacity) return {};
                *text = '\0';
                return {1, 0, 1};
            }
            const auto* value = reinterpret_cast<const char*>(gl_.GetString(a[0]));
            if (!value) return {};
            const auto length = std::strlen(value) + 1;
            if (length > request.output_capacity) return {};
            std::memcpy(transfer_, value, length);
            return {1, 0, static_cast<uint32_t>(length)};
        }
        case Op::GetError:
            return {1, context.pending_error ? std::exchange(context.pending_error, GL_NO_ERROR) : gl_.GetError(), 0};
        case Op::GetIntegerv: return get_state(context, request, gl_.GetIntegerv);
        case Op::GetInteger64v: return get_state(context, request, gl_.GetInteger64v);
        case Op::GetFloatv: return get_state(context, request, gl_.GetFloatv);
        case Op::GetBooleanv: return get_state(context, request, gl_.GetBooleanv);
        case Op::GetDoublev: return get_state(context, request, gl_.GetDoublev);
        case Op::GL11Vector: return vector_parameter(context, request);
        case Op::Viewport: gl_.Viewport(a[0], a[1], a[2], a[3]); break;
        case Op::ClearColor:
            gl_.ClearColor(std::bit_cast<float>(a[0]), std::bit_cast<float>(a[1]),
                           std::bit_cast<float>(a[2]), std::bit_cast<float>(a[3]));
            break;
        case Op::ColorMask:
            if (!gl_.ColorMask) return {};
            gl_.ColorMask(a[0] != 0, a[1] != 0, a[2] != 0, a[3] != 0);
            break;
        case Op::Clear: gl_.Clear(a[0]); break;
        case Op::ClearDepth: gl_.ClearDepth(std::bit_cast<double>((uint64_t(a[1]) << 32) | a[0])); break;
        case Op::DepthFunc: gl_.DepthFunc(a[0]); break;
        case Op::DepthMask: gl_.DepthMask(a[0] != 0); break;
        case Op::CullFace: gl_.CullFace(a[0]); break;
        case Op::FrontFace: gl_.FrontFace(a[0]); break;
        case Op::ClearStencil: gl_.ClearStencil(a[0]); break;
        case Op::StencilFunc: gl_.StencilFunc(a[0], a[1], a[2]); break;
        case Op::StencilMask: gl_.StencilMask(a[0]); break;
        case Op::StencilOp: gl_.StencilOp(a[0], a[1], a[2]); break;
        case Op::DrawArrays: gl_.DrawArrays(a[0], a[1], a[2]); break;
        case Op::DrawArraysInstanced:
            if (a[3] > INT32_MAX) return {};
            gl_.DrawArraysInstanced(a[0], a[1], a[2], a[3]);
            break;
        case Op::EnableClientArray: return enable_client_array(context, a[0], a[1] != 0);
        case Op::SetClientArray: return set_client_array(context, request);
        case Op::DrawClientArrays: return draw_client_arrays(context, request);
        case Op::ClientElementState: return client_element_state(context, request);
        case Op::ReadElementIndices: return read_element_indices(context, request);
        case Op::DrawClientElements: return draw_client_elements(context, request);
        case Op::DrawElementsBaseVertex:
        case Op::DrawElementsInstancedBaseVertex: {
            GLint buffer = 0;
            gl_.GetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &buffer);
            const bool instanced = request.op == Op::DrawElementsInstancedBaseVertex;
            if (!buffer && (!instanced || context.core || a[6])) return {};
            const uint64_t offset = buffer ? (uint64_t(a[4]) << 32) | a[3] : 0;
            const auto* indices = reinterpret_cast<const void*>(offset);
            if (instanced) {
                if (a[6] > INT32_MAX) return {};
                gl_.DrawElementsInstancedBaseVertex(a[0], a[1], a[2], indices, a[6], a[5]);
            } else {
                gl_.DrawElementsBaseVertex(a[0], a[1], a[2], indices, a[5]);
            }
            break;
        }
        case Op::Enable: gl_.Enable(a[0]); break;
        case Op::Disable: gl_.Disable(a[0]); break;
        case Op::IsEnabled: return {1, gl_.IsEnabled(a[0]), 0};
        case Op::Scissor: gl_.Scissor(a[0], a[1], a[2], a[3]); break;
        case Op::PolygonMode: gl_.PolygonMode(a[0], a[1]); break;
        case Op::BlendEquation: gl_.BlendEquation(a[0]); break;
        case Op::BlendEquationSeparate: gl_.BlendEquationSeparate(a[0], a[1]); break;
        case Op::BlendFuncSeparate: gl_.BlendFuncSeparate(a[0], a[1], a[2], a[3]); break;
        case Op::BlendBarrier: gl_.BlendBarrierKHR(); break;
        case Op::BlendColor: gl_.BlendColor(std::bit_cast<float>(a[0]), std::bit_cast<float>(a[1]),
                                           std::bit_cast<float>(a[2]), std::bit_cast<float>(a[3])); break;
        case Op::ActiveTexture: gl_.ActiveTexture(a[0]); break;
        case Op::BindTexture: gl_.BindTexture(a[0], a[1]); break;
        case Op::TexBuffer:
            if (!context.buffer_textures) return {};
            gl_.TexBuffer(a[0], a[1], a[2]);
            break;
        case Op::TexParameteri: gl_.TexParameteri(a[0], a[1], a[2]); break;
        case Op::TexParameteriv:
            if (request.input_size != texture_parameter_bytes(a[1])) return {};
            gl_.TexParameteriv(a[0], a[1], static_cast<const GLint*>(transfer_));
            break;
        case Op::GenSamplers: return generate_names(request, gl_.GenSamplers);
        case Op::DeleteSamplers: return delete_names(request, gl_.DeleteSamplers);
        case Op::IsSampler: return {1, gl_.IsSampler(a[0]), 0};
        case Op::BindSampler: gl_.BindSampler(a[0], a[1]); break;
        case Op::SetSamplerParameter: return set_sampler_parameter(request);
        case Op::GetSamplerParameter: return get_sampler_parameter(request);
        case Op::GenQueries: return generate_names(request, gl_.GenQueries);
        case Op::DeleteQueries: return delete_names(request, gl_.DeleteQueries);
        case Op::IsQuery: return {1, gl_.IsQuery(a[0]), 0};
        case Op::BeginQuery: gl_.BeginQuery(a[0], a[1]); break;
        case Op::EndQuery: gl_.EndQuery(a[0]); break;
        case Op::QueryCounter: gl_.QueryCounter(a[0], a[1]); break;
        case Op::GetQuery: return get_query(request, gl_.GetQueryiv);
        case Op::GetQueryObject:
            switch (static_cast<QueryValue>(a[2])) {
            case QueryValue::Int: return get_query(request, gl_.GetQueryObjectiv);
            case QueryValue::UnsignedInt: return get_query(request, gl_.GetQueryObjectuiv);
            case QueryValue::Int64:
                return context.timer_queries ? get_query(request, gl_.GetQueryObjecti64v) : Reply{};
            case QueryValue::UnsignedInt64:
                return context.timer_queries ? get_query(request, gl_.GetQueryObjectui64v) : Reply{};
            }
            return {};
        case Op::PixelStorei:
            switch (a[0]) {
            case GL_UNPACK_ALIGNMENT: case GL_UNPACK_ROW_LENGTH: case GL_UNPACK_IMAGE_HEIGHT: case GL_UNPACK_SKIP_IMAGES:
            case GL_UNPACK_SKIP_PIXELS: case GL_UNPACK_SKIP_ROWS: case GL_UNPACK_SWAP_BYTES: case GL_UNPACK_LSB_FIRST:
            case GL_PACK_ALIGNMENT: case GL_PACK_ROW_LENGTH: case GL_PACK_IMAGE_HEIGHT:
            case GL_PACK_SKIP_PIXELS: case GL_PACK_SKIP_ROWS: case GL_PACK_SKIP_IMAGES:
            case GL_PACK_SWAP_BYTES: case GL_PACK_LSB_FIRST:
                gl_.PixelStorei(a[0], a[1]);
                break;
            default: return {};
            }
            break;
        case Op::GetUnpackLayout: {
            if (request.input_size || request.output_capacity < sizeof(UnpackLayout)) return {};
            const auto layout = texture_unpack_layout(gl_.GetIntegerv, a[0] != 0);
            std::memcpy(transfer_, &layout, sizeof(layout));
            return {1, 0, sizeof(layout)};
        }
        case Op::TexImage2D:
        case Op::TexSubImage2D:
            return upload_texture(request);
        case Op::TexImage3D:
        case Op::TexSubImage3D:
            return upload_texture_3d(request);
        case Op::TexImage2DMultisample:
            if (a[3] > kMaxSide || a[4] > kMaxSide) return {};
            gl_.TexImage2DMultisample(a[0], a[1], a[2], a[3], a[4], a[5] != 0);
            break;
        case Op::SampleMaski: gl_.SampleMaski(a[0], a[1]); break;
        case Op::GenerateMipmap: gl_.GenerateMipmap(a[0]); break;
        case Op::ReadPixels:
            return read_pixels(request, a[0], a[1], a[2], a[3], a[4], a[5]);
        case Op::ReadPixelsPacked:
            return read_pixels_packed(context, request);
        case Op::GetTexImage:
            return get_tex_image(context, request);
        case Op::Present: return present(request, context);
        case Op::ClearBufferfv: clear_buffer(a, gl_.ClearBufferfv); break;
        case Op::ClearBufferiv: clear_buffer(a, gl_.ClearBufferiv); break;
        case Op::ClearBufferuiv: clear_buffer(a, gl_.ClearBufferuiv); break;
        case Op::ClearBufferfi:
            gl_.ClearBufferfi(a[0], std::bit_cast<GLint>(a[1]), std::bit_cast<GLfloat>(a[2]), std::bit_cast<GLint>(a[3]));
            break;
        case Op::GenFramebuffers: return generate_names(request, gl_.GenFramebuffers);
        case Op::BindFramebuffer: gl_.BindFramebuffer(a[0], a[1]); break;
        case Op::DeleteFramebuffers: return delete_names(request, gl_.DeleteFramebuffers);
        case Op::IsFramebuffer: return {1, gl_.IsFramebuffer(a[0]), 0};
        case Op::CheckFramebufferStatus: return {1, gl_.CheckFramebufferStatus(a[0]), 0};
        case Op::FramebufferTexture2D: gl_.FramebufferTexture2D(a[0], a[1], a[2], a[3], a[4]); break;
        case Op::FramebufferTexture1D: gl_.FramebufferTexture1D(a[0], a[1], a[2], a[3], a[4]); break;
        case Op::FramebufferTexture3D: gl_.FramebufferTexture3D(a[0], a[1], a[2], a[3], a[4], a[5]); break;
        case Op::FramebufferTextureLayer: gl_.FramebufferTextureLayer(a[0], a[1], a[2], a[3], a[4]); break;
        case Op::FramebufferRenderbuffer: gl_.FramebufferRenderbuffer(a[0], a[1], a[2], a[3]); break;
        case Op::GetFramebufferAttachmentParameteriv: {
            GLint value = 0;
            gl_.GetFramebufferAttachmentParameteriv(a[0], a[1], a[2], &value);
            return {1, static_cast<uint32_t>(value), 0};
        }
        case Op::BlitFramebuffer: {
            if (request.input_size != sizeof(BlitMode)) return {};
            const auto& mode = *static_cast<const BlitMode*>(transfer_);
            gl_.BlitFramebuffer(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], mode.mask, mode.filter);
            break;
        }
        case Op::GenRenderbuffers: return generate_names(request, gl_.GenRenderbuffers);
        case Op::BindRenderbuffer: gl_.BindRenderbuffer(a[0], a[1]); break;
        case Op::DeleteRenderbuffers: return delete_names(request, gl_.DeleteRenderbuffers);
        case Op::IsRenderbuffer: return {1, gl_.IsRenderbuffer(a[0]), 0};
        case Op::RenderbufferStorage:
            if (a[2] > kMaxSide || a[3] > kMaxSide) return {};
            gl_.RenderbufferStorage(a[0], a[1], a[2], a[3]);
            break;
        case Op::RenderbufferStorageMultisample:
            if (a[3] > kMaxSide || a[4] > kMaxSide) return {};
            gl_.RenderbufferStorageMultisample(a[0], a[1], a[2], a[3], a[4]);
            break;
        case Op::GetRenderbufferParameteriv: {
            GLint value = 0;
            gl_.GetRenderbufferParameteriv(a[0], a[1], &value);
            return {1, static_cast<uint32_t>(value), 0};
        }
        case Op::DrawBuffers:
            if (a[0] > request.input_size / sizeof(GLenum)) return {};
            gl_.DrawBuffers(a[0], static_cast<const GLenum*>(transfer_));
            break;
        case Op::DrawBuffer: gl_.DrawBuffer(a[0]); break;
        case Op::ReadBuffer: gl_.ReadBuffer(a[0]); break;
        case Op::CreateShader: return {1, gl_.CreateShader(a[0]), 0};
        case Op::ShaderSource: {
            const GLint size = request.input_size;
            const char* source = text;
            gl_.ShaderSource(a[0], 1, &source, &size);
            break;
        }
        case Op::CompileShader: gl_.CompileShader(a[0]); break;
        case Op::GetShaderiv: {
            GLint value = 0;
            gl_.GetShaderiv(a[0], a[1], &value);
            return {1, static_cast<uint32_t>(value), 0};
        }
        case Op::DeleteShader: gl_.DeleteShader(a[0]); break;
        case Op::GetShaderInfoLog:
        case Op::GetProgramInfoLog: {
            GLsizei length = 0;
            auto read_log = request.op == Op::GetShaderInfoLog ? gl_.GetShaderInfoLog : gl_.GetProgramInfoLog;
            if (request.output_capacity) text[0] = '\0';
            read_log(a[0], request.output_capacity, &length, request.output_capacity ? text : nullptr);
            const auto bytes = request.output_capacity ? static_cast<uint32_t>(length) + 1 : 0;
            return {1, static_cast<uint32_t>(length), bytes};
        }
        case Op::CreateProgram: return {1, gl_.CreateProgram(), 0};
        case Op::AttachShader: gl_.AttachShader(a[0], a[1]); break;
        case Op::DetachShader: gl_.DetachShader(a[0], a[1]); break;
        case Op::GetAttachedShaders: {
            if (request.input_size || request.output_capacity % sizeof(GLuint)) return {};
            const auto capacity = static_cast<GLsizei>(request.output_capacity / sizeof(GLuint));
            const GLenum previous = gl_.GetError();
            GLsizei count = 0;
            gl_.GetAttachedShaders(a[0], capacity, &count, static_cast<GLuint*>(transfer_));
            const GLenum error = gl_.GetError();
            if (!context.pending_error) context.pending_error = previous ? previous : error;
            if (error) return {1, 0, 0};
            if (count < 0 || count > capacity) return {};
            const auto written = static_cast<uint32_t>(count);
            return {1, written + 1, written * static_cast<uint32_t>(sizeof(GLuint))};
        }
        case Op::GetActiveUniform: {
            if (request.input_size || request.output_capacity < sizeof(ActiveUniform)) return {};
            const auto capacity = static_cast<GLsizei>(request.output_capacity - sizeof(ActiveUniform));
            auto* name = static_cast<char*>(transfer_) + sizeof(ActiveUniform);
            ActiveUniform uniform{};
            GLsizei length = 0;
            const GLenum previous = gl_.GetError();
            gl_.GetActiveUniform(a[0], a[1], capacity, &length, &uniform.array_size, &uniform.type, name);
            const GLenum error = gl_.GetError();
            if (!context.pending_error) context.pending_error = previous ? previous : error;
            if (error) return {1, 0, 0};
            if (length < 0 || (capacity && length >= capacity)) return {};
            std::memcpy(transfer_, &uniform, sizeof uniform);
            const auto name_bytes = capacity ? static_cast<uint32_t>(length) + 1 : 0;
            return {1, 0, static_cast<uint32_t>(sizeof uniform) + name_bytes};
        }
        case Op::LinkProgram: gl_.LinkProgram(a[0]); break;
        case Op::GetProgramiv: {
            if (a[1] == GL_COMPUTE_WORK_GROUP_SIZE) return {};
            GLint value = 0;
            gl_.GetProgramiv(a[0], a[1], &value);
            return {1, static_cast<uint32_t>(value), 0};
        }
        case Op::UseProgram: gl_.UseProgram(a[0]); break;
        case Op::IsProgram: return {1, gl_.IsProgram(a[0]), 0};
        case Op::IsShader: return {1, gl_.IsShader(a[0]), 0};
        case Op::DeleteProgram: gl_.DeleteProgram(a[0]); break;
        case Op::GenVertexArrays: return generate_names(request, gl_.GenVertexArrays);
        case Op::GenBuffers: return generate_names(request, gl_.GenBuffers);
        case Op::GenTextures: return generate_names(request, gl_.GenTextures);
        case Op::BindVertexArray: {
            GLint bound = 0;
            gl_.BindVertexArray(a[0]);
            gl_.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &bound);
            return {1, static_cast<uint32_t>(bound), 0};
        }
        case Op::DeleteVertexArrays: return delete_names(request, gl_.DeleteVertexArrays);
        case Op::DeleteBuffers: return delete_buffers(context, request);
        case Op::DeleteTextures: return delete_names(request, gl_.DeleteTextures);
        case Op::BindBuffer:
            if (a[0] != GL_ARRAY_BUFFER && a[0] != GL_ELEMENT_ARRAY_BUFFER && a[0] != GL_UNIFORM_BUFFER &&
                !(a[0] == GL_TRANSFORM_FEEDBACK_BUFFER && context.transform_feedback) &&
                !(a[0] == GL_TEXTURE_BUFFER && context.buffer_textures) &&
                a[0] != GL_PIXEL_PACK_BUFFER && !(a[0] == GL_PIXEL_UNPACK_BUFFER && !a[1])) return {};
            gl_.BindBuffer(a[0], a[1]);
            break;
        case Op::BindBufferBase:
            if (!indexed_buffer_target(context, a[0])) return {};
            gl_.BindBufferBase(a[0], a[1], a[2]);
            break;
        case Op::BindBufferRange: {
            if (!indexed_buffer_target(context, a[0])) return {};
            const uint64_t offset = (uint64_t(a[4]) << 32) | a[3];
            const uint64_t length = (uint64_t(a[6]) << 32) | a[5];
            if (a[2] && (offset > INT64_MAX || !length || length > INT64_MAX - offset)) return {};
            gl_.BindBufferRange(a[0], a[1], a[2], static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(length));
            break;
        }
        case Op::BufferData:
            if (a[1] > kTransferBytes || (request.input_size != 0 && request.input_size != a[1])) return {};
            redefine_buffer(context, a[0], a[1], request.input_size ? transfer_ : nullptr, a[2]);
            break;
        case Op::BufferSubData: {
            const uint64_t offset = (uint64_t(a[2]) << 32) | a[1];
            if (offset > INT64_MAX) return {};
            gl_.BufferSubData(a[0], static_cast<GLintptr>(offset), request.input_size, transfer_);
            break;
        }
        case Op::GetBufferSubData: {
            const uint64_t offset = uint64_t(a[2]) << 32 | a[1];
            if (offset > INTPTR_MAX) return {};
            return checked_query(context, request, request.output_capacity, [&] {
                gl_.GetBufferSubData(a[0], static_cast<GLintptr>(offset), request.output_capacity, transfer_);
            });
        }
        case Op::MapBufferRange: case Op::MapBuffer: return map_buffer(context, request);
        case Op::FlushMappedBufferRange: return flush_buffer_mapping(context, request);
        case Op::UnmapBuffer: return unmap_buffer(context, a[0]);
        case Op::GetBufferPointerv: return get_buffer_pointer(context, request);
        case Op::GetBufferParameteriv:
            return buffer_parameter(context, request, gl_.GetBufferParameteriv);
        case Op::GetBufferParameteri64v:
            return buffer_parameter(context, request, gl_.GetBufferParameteri64v);
        case Op::VertexAttribPointer: {
            GLint buffer = 0;
            gl_.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
            if (!buffer) return {};
            const uint64_t offset = (uint64_t(a[6]) << 32) | a[5];
            gl_.VertexAttribPointer(a[0], a[1], a[2], a[3] != 0, a[4], reinterpret_cast<const void*>(offset));
            break;
        }
        case Op::VertexAttribIPointer: {
            if (!gl_.VertexAttribIPointer) return {};
            GLint buffer = 0;
            gl_.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
            const uint64_t offset = uint64_t(a[5]) << 32 | a[4];
            if (!buffer) return mapping_error(context, GL_INVALID_OPERATION);
            gl_.VertexAttribIPointer(a[0], a[1], a[2], a[3], reinterpret_cast<const void*>(offset));
            break;
        }
        case Op::EnableVertexAttribArray: gl_.EnableVertexAttribArray(a[0]); break;
        case Op::DisableVertexAttribArray: gl_.DisableVertexAttribArray(a[0]); break;
        case Op::VertexAttribDivisor: gl_.VertexAttribDivisor(a[0], a[1]); break;
        case Op::VertexAttrib4f:
            gl_.VertexAttrib4f(a[0], std::bit_cast<GLfloat>(a[1]), std::bit_cast<GLfloat>(a[2]),
                               std::bit_cast<GLfloat>(a[3]), std::bit_cast<GLfloat>(a[4]));
            break;
        case Op::GetVertexAttrib:
            switch (VertexAttribValue(a[2])) {
            case VertexAttribValue::Int: return get_vertex_attrib(context, request, gl_.GetVertexAttribiv);
            case VertexAttribValue::Float: return get_vertex_attrib(context, request, gl_.GetVertexAttribfv);
            case VertexAttribValue::Double: return get_vertex_attrib(context, request, gl_.GetVertexAttribdv);
            default: return {};
            }
        case Op::GetAttribLocation:
        case Op::GetUniformLocation:
        case Op::GetUniformBlockIndex:
        case Op::GetFragDataLocation:
        case Op::GetFragDataIndex: {
            if (!request.input_size || text[request.input_size - 1] != '\0') return {};
            switch (request.op) {
            case Op::GetAttribLocation: return {1, static_cast<uint32_t>(gl_.GetAttribLocation(a[0], text)), 0};
            case Op::GetUniformLocation: return {1, static_cast<uint32_t>(gl_.GetUniformLocation(a[0], text)), 0};
            case Op::GetUniformBlockIndex: return {1, gl_.GetUniformBlockIndex(a[0], text), 0};
            case Op::GetFragDataLocation: return {1, static_cast<uint32_t>(gl_.GetFragDataLocation(a[0], text)), 0};
            default: return {1, static_cast<uint32_t>(gl_.GetFragDataIndex(a[0], text)), 0};
            }
        }
        case Op::UniformBlockBinding: gl_.UniformBlockBinding(a[0], a[1], a[2]); break;
        case Op::BindAttribLocation:
            if (!request.input_size || text[request.input_size - 1] != '\0') return {};
            gl_.BindAttribLocation(a[0], a[1], text);
            break;
        case Op::BindFragDataLocation:
        case Op::BindFragDataLocationIndexed:
            if (!request.input_size || text[request.input_size - 1] != '\0') return {};
            if (request.op == Op::BindFragDataLocation) gl_.BindFragDataLocation(a[0], a[1], text);
            else gl_.BindFragDataLocationIndexed(a[0], a[1], a[2], text);
            break;
        case Op::Uniform1i: gl_.Uniform1i(a[0], a[1]); break;
        case Op::UniformFloats:
            return uniform_vectors<GLfloat>(request, {gl_.Uniform1fv, gl_.Uniform2fv, gl_.Uniform3fv, gl_.Uniform4fv});
        case Op::UniformInts:
            return uniform_vectors<GLint>(request, {gl_.Uniform1iv, gl_.Uniform2iv, gl_.Uniform3iv, gl_.Uniform4iv});
        case Op::UniformUnsignedInts:
            if (!unsigned_uniforms_ || a[2] > 1 || (a[2] && request.input_size)) return {};
            return uniform_vectors<GLuint>(request, {gl_.Uniform1uiv, gl_.Uniform2uiv, gl_.Uniform3uiv, gl_.Uniform4uiv},
                                           a[2] ? a + 3 : nullptr);
        case Op::UniformMatrix4fv:
            if (request.input_size % (16 * sizeof(GLfloat))) return {};
            gl_.UniformMatrix4fv(a[0], request.input_size / (16 * sizeof(GLfloat)), a[1] != 0,
                                static_cast<const GLfloat*>(transfer_));
            break;
        case Op::Finish: gl_.Finish(); break;
        case Op::FenceSync: return fence_sync(context, a[0], a[1]);
        case Op::IsSync:
        case Op::DeleteSync:
        case Op::ClientWaitSync:
        case Op::ContinueClientWaitSync:
        case Op::WaitSync:
        case Op::GetSynciv:
            return sync_call(context, request);
        case Op::GL11Commands: return run_commands(request);
        case Op::Begin: gl_.Begin(a[0]); break;
        case Op::End: gl_.End(); break;
        case Op::Vertex3f:
            gl_.Vertex3f(std::bit_cast<GLfloat>(a[0]), std::bit_cast<GLfloat>(a[1]), std::bit_cast<GLfloat>(a[2]));
            break;
        case Op::Normal3f:
            gl_.Normal3f(std::bit_cast<GLfloat>(a[0]), std::bit_cast<GLfloat>(a[1]), std::bit_cast<GLfloat>(a[2]));
            break;
        case Op::Color4f:
            gl_.Color4f(std::bit_cast<GLfloat>(a[0]), std::bit_cast<GLfloat>(a[1]),
                        std::bit_cast<GLfloat>(a[2]), std::bit_cast<GLfloat>(a[3]));
            break;
        case Op::ShadeModel: gl_.ShadeModel(a[0]); break;
        case Op::MatrixMode: gl_.MatrixMode(a[0]); break;
        case Op::LoadIdentity: gl_.LoadIdentity(); break;
        case Op::PushMatrix: gl_.PushMatrix(); break;
        case Op::PopMatrix: gl_.PopMatrix(); break;
        case Op::Translatef:
            gl_.Translatef(std::bit_cast<GLfloat>(a[0]), std::bit_cast<GLfloat>(a[1]), std::bit_cast<GLfloat>(a[2]));
            break;
        case Op::Rotatef:
            gl_.Rotatef(std::bit_cast<GLfloat>(a[0]), std::bit_cast<GLfloat>(a[1]),
                        std::bit_cast<GLfloat>(a[2]), std::bit_cast<GLfloat>(a[3]));
            break;
        case Op::Projection: {
            GLdouble planes[6];
            if (request.input_size != sizeof(planes)) return {};
            std::memcpy(planes, transfer_, sizeof(planes));
            const auto project = a[0] ? gl_.Frustum : gl_.Ortho;
            project(planes[0], planes[1], planes[2], planes[3], planes[4], planes[5]);
            break;
        }
        case Op::Lightfv:
        case Op::Materialfv: {
            const GLfloat values[] = {std::bit_cast<GLfloat>(a[2]), std::bit_cast<GLfloat>(a[3]),
                                      std::bit_cast<GLfloat>(a[4]), std::bit_cast<GLfloat>(a[5])};
            const auto set = request.op == Op::Lightfv ? gl_.Lightfv : gl_.Materialfv;
            set(a[0], a[1], values);
            break;
        }
        case Op::GenLists: return {1, gl_.GenLists(a[0]), 0};
        case Op::NewList: gl_.NewList(a[0], a[1]); break;
        case Op::EndList: gl_.EndList(); break;
        case Op::CallList: gl_.CallList(a[0]); break;
        case Op::DeleteLists: gl_.DeleteLists(a[0], a[1]); break;
        case Op::LineWidth:
            if (!gl_.LineWidth) return {};
            gl_.LineWidth(std::bit_cast<GLfloat>(a[0]));
            break;
        case Op::PointSize:
            if (!gl_.PointSize) return {};
            gl_.PointSize(std::bit_cast<GLfloat>(a[0]));
            break;
        case Op::RasterPos2i:
            if (!gl_.RasterPos2i) return {};
            gl_.RasterPos2i(a[0], a[1]);
            break;
        case Op::Rectf:
            if (!gl_.Rectf) return {};
            gl_.Rectf(std::bit_cast<GLfloat>(a[0]), std::bit_cast<GLfloat>(a[1]),
                      std::bit_cast<GLfloat>(a[2]), std::bit_cast<GLfloat>(a[3]));
            break;
        case Op::TexCoord2f:
            if (!gl_.TexCoord2f) return {};
            gl_.TexCoord2f(std::bit_cast<GLfloat>(a[0]), std::bit_cast<GLfloat>(a[1]));
            break;
        case Op::TexEnvf:
            if (!gl_.TexEnvf) return {};
            gl_.TexEnvf(a[0], a[1], std::bit_cast<GLfloat>(a[2]));
            break;
        case Op::TexEnvi:
            if (context.core || !gl_.TexEnvi) return {};
            gl_.TexEnvi(a[0], a[1], std::bit_cast<GLint>(a[2]));
            break;
        case Op::GetTexEnviv: {
            const uint32_t size = (a[1] == GL_TEXTURE_ENV_COLOR ? 4 : 1) * sizeof(GLint);
            if (context.core || !gl_.GetTexEnviv || size > request.output_capacity) return {};
            std::memset(transfer_, 0, size);
            gl_.GetTexEnviv(a[0], a[1], static_cast<GLint*>(transfer_));
            return {1, 0, size};
        }
        case Op::PushAttrib:
            if (context.core || !gl_.PushAttrib) return {};
            gl_.PushAttrib(a[0]);
            break;
        case Op::PopAttrib:
            if (context.core || !gl_.PopAttrib) return {};
            gl_.PopAttrib();
            break;
        case Op::DrawPixels: return draw_pixels(request);
        case Op::CallLists: {
            const auto bytes = list_name_bytes(a[1]);
            if (!gl_.CallLists || !bytes || a[0] > INT32_MAX ||
                uint64_t(a[0]) * bytes != request.input_size) return {};
            gl_.CallLists(a[0], a[1], transfer_);
            break;
        }
        case Op::Bitmap: return bitmap(context, request);
        case Op::Map2: return map2(context, request);
        case Op::SelectBuffer: return mode_buffer<GLuint>(context, request);
        case Op::FeedbackBuffer: return mode_buffer<GLfloat>(context, request);
        case Op::RenderMode: return render_mode(context, request);
        case Op::FontBitmapList: return font_bitmap_list(context, request);
        case Op::FramebufferTexture:
            if (!context.layered_framebuffer) return {};
            gl_.FramebufferTexture(a[0], a[1], a[2], std::bit_cast<GLint>(a[3]));
            break;
        case Op::EnableIndexed:
            if (!context.indexed_state) return {};
            (a[2] ? gl_.Enablei : gl_.Disablei)(a[0], a[1]);
            break;
        case Op::IsEnabledIndexed:
            if (!context.indexed_state) return {};
            return {1, gl_.IsEnabledi(a[0], a[1]), 0};
        case Op::TransformFeedbackVaryings:
            if (!context.transform_feedback) return {};
            return transform_feedback_varyings(context, request);
        case Op::BeginTransformFeedback:
            if (!context.transform_feedback) return {};
            gl_.BeginTransformFeedback(a[0]);
            break;
        case Op::EndTransformFeedback:
            if (!context.transform_feedback) return {};
            gl_.EndTransformFeedback();
            break;
        case Op::VertexAttribP3ui:
            if (!context.packed_vertex_attrib) return {};
            gl_.VertexAttribP3ui(a[0], a[1], a[2] != 0, a[3]);
            break;
        case Op::VertexAttrib4Nubv: {
            if (!gl_.VertexAttrib4Nubv) return {};
            GLubyte values[4];
            std::memcpy(values, &a[1], sizeof(values));
            gl_.VertexAttrib4Nubv(a[0], values);
            break;
        }
        default: return {};
        }
        return {1, 0, 0};
    }

private:
    static bool indexed_buffer_target(const Context& context, GLenum target)
    {
        return target == GL_UNIFORM_BUFFER ||
               (target == GL_TRANSFORM_FEEDBACK_BUFFER && context.transform_feedback);
    }

    Reply transform_feedback_varyings(Context& context, const Request& request)
    {
        const uint32_t count = request.args[1];
        if (count > request.input_size || count > kTransferBytes / sizeof(GLchar*)) return {};
        auto names = std::unique_ptr<const GLchar*[]>(count ? new (std::nothrow) const GLchar*[count] : nullptr);
        if (count && !names) return mapping_error(context, GL_OUT_OF_MEMORY);
        const auto* text = static_cast<const GLchar*>(transfer_);
        const auto* end = text + request.input_size;
        for (uint32_t i = 0; i < count; ++i) {
            const auto* terminator = static_cast<const GLchar*>(std::memchr(text, '\0', end - text));
            if (!terminator) return {};
            names[i] = text;
            text = terminator + 1;
        }
        if (text != end) return {};
        gl_.TransformFeedbackVaryings(request.args[0], count, names.get(), request.args[2]);
        return {1, 0, 0};
    }

    Reply bitmap(Context& context, const Request& request)
    {
        const auto& a = request.args;
        if (!gl_.Bitmap || context.core || a[0] > INT32_MAX || a[1] > INT32_MAX) return {};
        GLint buffer = 0;
        gl_.GetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &buffer);
        const GLubyte* data = nullptr;
        if (buffer) {
            if (request.input_size) return {};
            data = reinterpret_cast<const GLubyte*>((uint64_t(a[7]) << 32) | a[6]);
        } else if (a[0] && a[1]) {
            uint32_t bytes = 0;
            if (!bitmap_span(a[0], a[1], texture_unpack_layout(gl_.GetIntegerv, false), bytes) ||
                bytes != request.input_size) return {};
            data = static_cast<const GLubyte*>(transfer_);
        } else if (request.input_size) {
            return {};
        }
        gl_.Bitmap(a[0], a[1], std::bit_cast<GLfloat>(a[2]), std::bit_cast<GLfloat>(a[3]),
                   std::bit_cast<GLfloat>(a[4]), std::bit_cast<GLfloat>(a[5]), data);
        return {1, 0, 0};
    }

    Reply map2(Context& context, const Request& request)
    {
        const auto& a = request.args;
        const auto components = map2_components(a[0]);
        const auto element = a[3] ? sizeof(GLdouble) : sizeof(GLfloat);
        if (context.core || !gl_.Map2f || !gl_.Map2d || !components || !a[1] || !a[2] || a[3] > 1)
            return {};
        GLint max_order = 0;
        gl_.GetIntegerv(GL_MAX_EVAL_ORDER, &max_order);
        if (max_order <= 0 || a[1] > static_cast<uint32_t>(max_order) ||
            a[2] > static_cast<uint32_t>(max_order) ||
            sizeof(EvaluatorDomain) + uint64_t(a[1]) * a[2] * components * element != request.input_size)
            return {};
        EvaluatorDomain domain;
        std::memcpy(&domain, transfer_, sizeof(domain));
        const auto* points = static_cast<const char*>(transfer_) + sizeof(domain);
        if (a[3])
            gl_.Map2d(a[0], domain.u1, domain.u2, a[2] * components, a[1],
                      domain.v1, domain.v2, components, a[2], reinterpret_cast<const GLdouble*>(points));
        else
            gl_.Map2f(a[0], domain.u1, domain.u2, a[2] * components, a[1],
                      domain.v1, domain.v2, components, a[2], reinterpret_cast<const GLfloat*>(points));
        return {1, 0, 0};
    }

    template<typename T>
    Reply mode_buffer(Context& context, const Request& request)
    {
        constexpr bool selection = std::is_same_v<T, GLuint>;
        const auto count = request.args[0];
        const auto type = request.args[1];
        if (context.core || !gl_.SelectBuffer || !gl_.FeedbackBuffer || count > kTransferBytes / sizeof(T))
            return {};
        GLint mode = 0;
        gl_.GetIntegerv(GL_RENDER_MODE, &mode);
        if (mode == (selection ? GL_SELECT : GL_FEEDBACK)) return mapping_error(context, GL_INVALID_OPERATION);
        if (!selection && (type < GL_2D || type > GL_4D_COLOR_TEXTURE))
            return mapping_error(context, GL_INVALID_ENUM);
        std::unique_ptr<T[]> buffer(new (std::nothrow) T[count ? count : 1]{});
        if (!buffer) return mapping_error(context, GL_OUT_OF_MEMORY);
        if constexpr (selection) {
            gl_.SelectBuffer(count, buffer.get());
            context.selection = std::move(buffer);
            context.selection_count = count;
        } else {
            gl_.FeedbackBuffer(count, type, buffer.get());
            context.feedback = std::move(buffer);
            context.feedback_count = count;
        }
        return {1, 1, 0};
    }

    Reply render_mode(Context& context, const Request& request)
    {
        if (context.core || !gl_.RenderMode) return {};
        const auto next = request.args[0];
        if (next != GL_RENDER && next != GL_SELECT && next != GL_FEEDBACK)
            return mapping_error(context, GL_INVALID_ENUM);
        if ((next == GL_SELECT && !context.selection_count) || (next == GL_FEEDBACK && !context.feedback_count))
            return mapping_error(context, GL_INVALID_OPERATION);
        GLint previous = 0;
        gl_.GetIntegerv(GL_RENDER_MODE, &previous);
        const GLint result = gl_.RenderMode(next);
        uint32_t bytes = 0;
        const void* data = nullptr;
        if (previous == GL_SELECT) {
            data = context.selection.get();
            uint32_t words = 0;
            if (result < 0) words = context.selection_count;
            for (GLint hit = 0; hit < result; ++hit) {
                if (context.selection_count - words < 3 ||
                    context.selection[words] > context.selection_count - words - 3) return {};
                words += 3 + context.selection[words];
            }
            bytes = words * sizeof(GLuint);
        } else if (previous == GL_FEEDBACK) {
            data = context.feedback.get();
            const auto count = result < 0 ? context.feedback_count : static_cast<uint32_t>(result);
            if (count > context.feedback_count) return {};
            bytes = count * sizeof(GLfloat);
        }
        if (bytes > request.output_capacity) return {};
        if (bytes) std::memcpy(transfer_, data, bytes);
        return {1, static_cast<uint32_t>(result), bytes};
    }

    Reply font_bitmap_list(Context& context, const Request& request)
    {
        const auto& a = request.args;
        uint32_t bytes = 0;
        if (context.core || !gl_.Bitmap || !gl_.NewList || !gl_.EndList ||
            !a[0] || a[1] > INT32_MAX || a[2] > INT32_MAX ||
            !bitmap_span(a[1], a[2], {}, bytes) || bytes != request.input_size) return {};
        GLint list = 0;
        gl_.GetIntegerv(GL_LIST_INDEX, &list);
        if (list) return {};
        const GLenum previous = gl_.GetError();
        constexpr GLenum names[] = {GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_PIXELS,
                                    GL_UNPACK_SKIP_ROWS, GL_UNPACK_LSB_FIRST};
        constexpr GLint defaults[] = {4, 0, 0, 0, GL_FALSE};
        GLint saved[std::size(names)]{};
        GLint buffer = 0;
        gl_.GetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &buffer);
        gl_.BindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
        for (size_t i = 0; i < std::size(names); ++i) {
            gl_.GetIntegerv(names[i], &saved[i]);
            gl_.PixelStorei(names[i], defaults[i]);
        }
        gl_.NewList(a[0], GL_COMPILE);
        gl_.Bitmap(a[1], a[2], std::bit_cast<GLfloat>(a[3]), std::bit_cast<GLfloat>(a[4]),
                   std::bit_cast<GLfloat>(a[5]), std::bit_cast<GLfloat>(a[6]),
                   bytes ? static_cast<const GLubyte*>(transfer_) : nullptr);
        gl_.EndList();
        for (size_t i = 0; i < std::size(names); ++i) gl_.PixelStorei(names[i], saved[i]);
        gl_.BindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(buffer));
        const GLenum error = gl_.GetError();
        if (!context.pending_error) context.pending_error = previous ? previous : error;
        return {1, error == GL_NO_ERROR, 0};
    }

    Reply run_commands(const Request& request)
    {
        if (!request.input_size || request.input_size % sizeof(GL11Command) ||
            request.input_size > kMaxGL11Commands * sizeof(GL11Command)) return {};
        const auto* data = static_cast<const unsigned char*>(transfer_);
        uint32_t result = 0;
        for (uint32_t i = 0; i < request.input_size; i += sizeof(GL11Command)) {
            GL11Command command;
            std::memcpy(&command, data + i, sizeof(command));
            switch (command.function) {
#define GL11_ENTRY(name) \
            case Scalar::name: \
                if (!gl_.name) return {}; \
                result = command.invoke(gl_.name); \
                break;
#include "gl11_commands.inc"
            default: return {};
            }
        }
        return {1, result, 0};
    }

    static constexpr GLenum client_arrays_[] = {GL_VERTEX_ARRAY, GL_COLOR_ARRAY, GL_NORMAL_ARRAY, GL_TEXTURE_COORD_ARRAY};

    bool default_legacy_array(const Context& context) const
    {
        if (context.core || !gl_.has_client_arrays()) return false;
        GLint bound = 0;
        gl_.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &bound);
        return bound == 0;
    }

    void configure_array(ClientArray array, uint32_t components, GLenum type, GLsizei stride, const void* data)
    {
        switch (array) {
        case ClientArray::Vertex: gl_.VertexPointer(components, type, stride, data); break;
        case ClientArray::Color: gl_.ColorPointer(components, type, stride, data); break;
        case ClientArray::Normal: gl_.NormalPointer(type, stride, data); break;
        case ClientArray::TexCoord: gl_.TexCoordPointer(components, type, stride, data); break;
        case ClientArray::Count: break;
        }
    }

    Reply enable_client_array(Context& context, uint32_t index, bool enabled)
    {
        if (index >= context.arrays.size() || !default_legacy_array(context)) return {};
        auto& state = context.arrays[index];
        state.enabled = enabled;
        // Client pointers only become live while the draw has a validated payload.
        const auto toggle = enabled && state.buffer_backed ? gl_.EnableClientState : gl_.DisableClientState;
        toggle(client_arrays_[index]);
        return {1, 1, 0};
    }

    Reply set_client_array(Context& context, const Request& request)
    {
        const auto& a = request.args;
        const auto array = ClientArray(a[0]);
        if (!client_element_bytes(array, a[1], a[2]) || a[3] > INT32_MAX || !default_legacy_array(context)) return {};
        GLint buffer = 0;
        gl_.GetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
        auto& state = context.arrays[a[0]];
        state.buffer_backed = buffer != 0;
        if (state.buffer_backed) {
            const auto offset = (uint64_t(a[5]) << 32) | a[4];
            configure_array(array, a[1], a[2], a[3], reinterpret_cast<const void*>(offset));
        }
        const auto toggle = state.enabled && state.buffer_backed ? gl_.EnableClientState : gl_.DisableClientState;
        toggle(client_arrays_[a[0]]);
        return {1, buffer ? 2u : 1u, 0};
    }

    bool validate_client_streams(const Context& context, uint32_t stream_count, uint64_t end,
                                 uint32_t data_start, uint32_t input_size) const
    {
        if (stream_count > context.arrays.size() || data_start > input_size) return false;
        const auto* streams = static_cast<const ClientStream*>(transfer_);
        std::array<bool, static_cast<size_t>(ClientArray::Count)> seen{};
        for (uint32_t index = 0; index < stream_count; ++index) {
            const auto& stream = streams[index];
            const auto item_bytes = client_element_bytes(stream.array, stream.components, stream.type);
            const auto role = static_cast<size_t>(stream.array);
            if (!item_bytes || stream.offset < data_start || stream.offset % 8 ||
                stream.offset + end * item_bytes > input_size || seen[role] ||
                !context.arrays[role].enabled || context.arrays[role].buffer_backed) return false;
            seen[role] = true;
        }
        for (size_t index = 0; index < seen.size(); ++index)
            if (context.arrays[index].enabled && !context.arrays[index].buffer_backed && !seen[index]) return false;
        return true;
    }

    bool push_client_data(Context& context, uint32_t stream_count, uint32_t input_size)
    {
        if (!context.client_buffer) gl_.GenBuffers(1, &context.client_buffer);
        if (!context.client_buffer) return false;
        gl_.PushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
        gl_.BindBuffer(GL_ARRAY_BUFFER, context.client_buffer);
        gl_.BufferData(GL_ARRAY_BUFFER, input_size, transfer_, GL_STREAM_DRAW);
        const auto* streams = static_cast<const ClientStream*>(transfer_);
        for (uint32_t index = 0; index < stream_count; ++index) {
            const auto& stream = streams[index];
            configure_array(stream.array, stream.components, stream.type, 0,
                            reinterpret_cast<const void*>(static_cast<uintptr_t>(stream.offset)));
            gl_.EnableClientState(client_arrays_[static_cast<size_t>(stream.array)]);
        }
        return true;
    }

    Reply draw_client_arrays(Context& context, const Request& request)
    {
        const auto& a = request.args;
        if (a[1] > INT32_MAX || !a[2] || a[2] > INT32_MAX || !a[3] || a[3] > context.arrays.size() ||
            a[4] > INT32_MAX || (a[4] && !context.instancing) ||
            !default_legacy_array(context) ||
            !validate_client_streams(context, a[3], uint64_t(a[1]) + a[2], a[3] * sizeof(ClientStream), request.input_size) ||
            !push_client_data(context, a[3], request.input_size)) return {};
        if (a[4]) gl_.DrawArraysInstanced(a[0], a[1], a[2], a[4]);
        else gl_.DrawArrays(a[0], a[1], a[2]);
        gl_.PopClientAttrib();
        return {1, 0, 0};
    }

    uint64_t restart_index(const Context& context, uint32_t index_bytes) const
    {
        if (context.fixed_restart_supported && gl_.IsEnabled(GL_PRIMITIVE_RESTART_FIXED_INDEX))
            return UINT32_MAX >> (32 - 8 * index_bytes);
        if (context.restart_supported && gl_.IsEnabled(GL_PRIMITIVE_RESTART)) {
            GLint index = 0;
            gl_.GetIntegerv(GL_PRIMITIVE_RESTART_INDEX, &index);
            return static_cast<uint32_t>(index);
        }
        return UINT64_MAX;
    }

    Reply client_element_state(const Context& context, const Request& request)
    {
        const auto bytes = request.args[1];
        if ((bytes != 1 && bytes != 2 && bytes != 4) || request.output_capacity < sizeof(uint64_t) ||
            !default_legacy_array(context)) return {};
        GLint buffer = 0;
        gl_.GetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &buffer);
        const uint64_t restart = request.args[0] ? restart_index(context, bytes) : UINT64_MAX;
        std::memcpy(transfer_, &restart, sizeof(restart));
        return {1, static_cast<uint32_t>(buffer), sizeof(restart)};
    }

    Reply read_element_indices(const Context& context, const Request& request)
    {
        if (!default_legacy_array(context)) return {};
        const uint64_t offset = (uint64_t(request.args[1]) << 32) | request.args[0];
        const uint32_t bytes = request.output_capacity;
        GLint buffer = 0, size = 0, mapped = 0;
        gl_.GetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &buffer);
        if (!buffer || !bytes) return {};
        gl_.GetBufferParameteriv(GL_ELEMENT_ARRAY_BUFFER, GL_BUFFER_SIZE, &size);
        gl_.GetBufferParameteriv(GL_ELEMENT_ARRAY_BUFFER, GL_BUFFER_MAPPED, &mapped);
        if (mapped || size < 0 || offset > static_cast<uint32_t>(size) ||
            bytes > static_cast<uint32_t>(size) - offset) return {};
        gl_.GetBufferSubData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLintptr>(offset), bytes, transfer_);
        return {1, 0, bytes};
    }

    Reply draw_client_elements(Context& context, const Request& request)
    {
        const auto& a = request.args;
        const uint32_t bytes = client_index_bytes(a[2]), count = a[1], stream_count = a[4], instances = a[5];
        const auto base = std::bit_cast<int32_t>(a[3]);
        if (!bytes || count > INT32_MAX || stream_count > context.arrays.size() ||
            instances > INT32_MAX || (instances && !context.instancing) ||
            !default_legacy_array(context)) return {};
        const uint32_t indices = stream_count * sizeof(ClientStream);
        const uint64_t data_start = indices + uint64_t(count) * bytes;
        if (data_start > request.input_size) return {};
        uint64_t end = 0;
        if (stream_count && !client_vertex_end(static_cast<const char*>(transfer_) + indices,
                                                count, bytes, base, restart_index(context, bytes), end)) return {};
        if (!validate_client_streams(context, stream_count, end, static_cast<uint32_t>(data_start), request.input_size) ||
            !push_client_data(context, stream_count, request.input_size)) return {};
        gl_.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, context.client_buffer);
        const auto* index_offset = reinterpret_cast<const void*>(static_cast<uintptr_t>(indices));
        if (instances) gl_.DrawElementsInstancedBaseVertex(a[0], count, a[2], index_offset, instances, base);
        else gl_.DrawElementsBaseVertex(a[0], count, a[2], index_offset, base);
        gl_.PopClientAttrib();
        return {1, 0, 0};
    }

    template<typename Fn>
    Reply checked_query(Context& context, const Request& request, uint32_t bytes, Fn query)
    {
        if (bytes > request.output_capacity) return {};
        // Some drivers write the destination even for an invalid query.
        // Only copy a successful result, and preserve earlier GL errors.
        const GLenum previous = gl_.GetError();
        std::memset(transfer_, 0, bytes);
        query();
        const GLenum error = gl_.GetError();
        if (!context.pending_error) context.pending_error = previous ? previous : error;
        return {1, 0, error ? 0 : bytes};
    }

    Reply vector_parameter(Context& context, const Request& request)
    {
        const auto& a = request.args;
        const GLenum target = a[1], pname = a[2];
        const GLint level = std::bit_cast<GLint>(a[3]);
        switch (static_cast<Vector>(a[0])) {
#define GL11_INPUT(fn, type, count, ...) \
        case Vector::fn: \
            if (!gl_.fn || request.input_size != sizeof(type) * (count)) return {}; \
            gl_.fn(__VA_ARGS__ __VA_OPT__(,) static_cast<const type*>(transfer_)); \
            return {1, 0, 0};
#define GL11_OUTPUT(fn, type, count, ...) \
        case Vector::fn: \
            if (!gl_.fn) return {}; \
            return checked_query(context, request, sizeof(type) * (count), \
                                 [&] { gl_.fn(__VA_ARGS__, static_cast<type*>(transfer_)); });
#define GL11_IN0(fn, type, n) GL11_INPUT(fn, type, n)
#define GL11_IN1(fn, type, n) GL11_INPUT(fn, type, n, pname)
#define GL11_IN2(fn, type, n) GL11_INPUT(fn, type, n, target, pname)
#define GL11_OUT1(fn, type, n) GL11_OUTPUT(fn, type, n, pname)
#define GL11_OUT2(fn, type, n) GL11_OUTPUT(fn, type, n, target, pname)
#define GL11_OUT3(fn, type, n) GL11_OUTPUT(fn, type, n, target, level, pname)
#include "gl11_vectors.inc"
#undef GL11_INPUT
#undef GL11_OUTPUT
        default: return {};
        }
    }

    uint32_t state_count(GLenum name)
    {
        if (const GLenum query = size_query(name)) {
            GLint count = 0;
            gl_.GetIntegerv(query, &count);
            return count > 0 ? static_cast<uint32_t>(count) : 0;
        }
        switch (name) {
        case GL_MODELVIEW_MATRIX: case GL_PROJECTION_MATRIX: case GL_TEXTURE_MATRIX:
        case GL_TRANSPOSE_MODELVIEW_MATRIX: case GL_TRANSPOSE_PROJECTION_MATRIX:
        case GL_TRANSPOSE_TEXTURE_MATRIX: case GL_COLOR_MATRIX: case GL_TRANSPOSE_COLOR_MATRIX:
        case GL_CURRENT_MATRIX_ARB: case GL_TRANSPOSE_CURRENT_MATRIX_ARB: return 16;
        case GL_VIEWPORT: case GL_SCISSOR_BOX: case GL_COLOR_WRITEMASK:
        case GL_CURRENT_COLOR: case GL_CURRENT_SECONDARY_COLOR:
        case GL_CURRENT_RASTER_COLOR: case GL_CURRENT_RASTER_SECONDARY_COLOR:
        case GL_CURRENT_TEXTURE_COORDS: case GL_CURRENT_RASTER_TEXTURE_COORDS:
        case GL_CURRENT_RASTER_POSITION: case GL_COLOR_CLEAR_VALUE: case GL_ACCUM_CLEAR_VALUE:
        case GL_BLEND_COLOR: case GL_FOG_COLOR: case GL_LIGHT_MODEL_AMBIENT:
        case GL_MAP2_GRID_DOMAIN: case GL_PATCH_DEFAULT_OUTER_LEVEL: return 4;
        case GL_CURRENT_NORMAL: case GL_POINT_DISTANCE_ATTENUATION: return 3;
        case GL_MAP1_GRID_DOMAIN: case GL_MAP2_GRID_SEGMENTS: case GL_DEPTH_RANGE:
        case GL_LINE_WIDTH_RANGE: case GL_POINT_SIZE_RANGE: case GL_ALIASED_LINE_WIDTH_RANGE:
        case GL_ALIASED_POINT_SIZE_RANGE: case GL_MAX_VIEWPORT_DIMS: case GL_POLYGON_MODE:
        case GL_PATCH_DEFAULT_INNER_LEVEL: case GL_VIEWPORT_BOUNDS_RANGE: return 2;
        default: return 1;
        }
    }

    template<typename T>
    Reply get_state(Context& context, const Request& request, void (*query)(GLenum, T*))
    {
        const GLenum name = request.args[0];
        const auto count = state_count(name);
        if (!query || count > kTransferBytes / sizeof(T)) return {};
        // The driver always writes into the full shared transfer area. The
        // caller receives exactly the elements belonging to this query.
        return checked_query(context, request, count * sizeof(T), [&] {
            auto* values = static_cast<T*>(transfer_);
            if (name != GL_NUM_EXTENSIONS) query(name, values);
            if constexpr (!std::is_same_v<T, GLboolean>) {
                if ((name == GL_MAX_TEXTURE_SIZE || name == GL_MAX_RENDERBUFFER_SIZE) && *values > T(kMaxSide))
                    *values = T(kMaxSide);
            }
        });
    }

    bool unpack_matches(const Request& request, uint32_t width, uint32_t height, uint32_t depth, bool layered,
                        GLenum format, GLenum type, bool allocate = false)
    {
        if (width > kMaxSide || height > kMaxSide || depth > kMaxSide) return false;
        GLint buffer = 0;
        gl_.GetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &buffer);
        if (buffer) return false;
        if (!request.input_size) return allocate || !width || !height || !depth;
        uint32_t bytes = 0;
        return image_span(width, height, depth, texture_pixel_bytes(format, type),
                          texture_unpack_layout(gl_.GetIntegerv, layered), bytes) && bytes == request.input_size;
    }

    Reply draw_pixels(const Request& request)
    {
        const auto& a = request.args;
        if (!gl_.DrawPixels || !unpack_matches(request, a[0], a[1], 1, false, a[2], a[3])) return {};
        gl_.DrawPixels(a[0], a[1], a[2], a[3], transfer_);
        return {1, 0, 0};
    }

    Reply generate_names(const Request& request, PFNGLGENBUFFERSPROC generate)
    {
        const auto count = request.args[0];
        if (count > request.output_capacity / sizeof(GLuint)) return {};
        const uint32_t bytes = count * sizeof(GLuint);
        std::memset(transfer_, 0, bytes);
        generate(count, static_cast<GLuint*>(transfer_));
        return {1, 0, bytes};
    }

    Reply delete_names(const Request& request, PFNGLDELETEBUFFERSPROC erase)
    {
        const auto count = request.args[0];
        if (count > request.input_size / sizeof(GLuint)) return {};
        erase(count, static_cast<const GLuint*>(transfer_));
        return {1, 0, 0};
    }

    Reply set_sampler_parameter(const Request& request)
    {
        const auto& a = request.args;
        if (request.input_size != sampler_parameter_bytes(a[1])) return {};
        switch (static_cast<SamplerValue>(a[2])) {
        case SamplerValue::Int: gl_.SamplerParameteriv(a[0], a[1], static_cast<const GLint*>(transfer_)); break;
        case SamplerValue::Float: gl_.SamplerParameterfv(a[0], a[1], static_cast<const GLfloat*>(transfer_)); break;
        case SamplerValue::SignedInteger: gl_.SamplerParameterIiv(a[0], a[1], static_cast<const GLint*>(transfer_)); break;
        case SamplerValue::UnsignedInteger: gl_.SamplerParameterIuiv(a[0], a[1], static_cast<const GLuint*>(transfer_)); break;
        default: return {};
        }
        return {1, 0, 0};
    }

    Reply get_sampler_parameter(const Request& request)
    {
        const auto& a = request.args;
        const auto bytes = sampler_parameter_bytes(a[1]);
        if (request.input_size != bytes || request.output_capacity < bytes) return {};
        switch (static_cast<SamplerValue>(a[2])) {
        case SamplerValue::Int: gl_.GetSamplerParameteriv(a[0], a[1], static_cast<GLint*>(transfer_)); break;
        case SamplerValue::Float: gl_.GetSamplerParameterfv(a[0], a[1], static_cast<GLfloat*>(transfer_)); break;
        case SamplerValue::SignedInteger: gl_.GetSamplerParameterIiv(a[0], a[1], static_cast<GLint*>(transfer_)); break;
        case SamplerValue::UnsignedInteger: gl_.GetSamplerParameterIuiv(a[0], a[1], static_cast<GLuint*>(transfer_)); break;
        default: return {};
        }
        return {1, 0, bytes};
    }

    template<typename T>
    Reply get_query(const Request& request, void (*query)(GLuint, GLenum, T*))
    {
        if (request.input_size != sizeof(T) || request.output_capacity < sizeof(T)) return {};
        query(request.args[0], request.args[1], static_cast<T*>(transfer_));
        return {1, 0, sizeof(T)};
    }

    template<typename T>
    Reply get_vertex_attrib(Context& context, const Request& request, void (*query)(GLuint, GLenum, T*))
    {
        const uint32_t bytes = (request.args[1] == GL_CURRENT_VERTEX_ATTRIB ? 4 : 1) * sizeof(T);
        return checked_query(context, request, bytes, [&] {
            query(request.args[0], request.args[1], static_cast<T*>(transfer_));
        });
    }

    template<typename T>
    Reply uniform_vectors(const Request& request, const std::array<void (*)(GLint, GLsizei, const T*), 4>& setters,
                          const T* inline_value = nullptr)
    {
        const auto components = request.args[1];
        if (!components || components > setters.size()) return {};
        const uint32_t vector_bytes = components * sizeof(T);
        if (request.input_size % vector_bytes) return {};
        const auto count = inline_value ? 1 : request.input_size / vector_bytes;
        setters[components - 1](static_cast<GLint>(request.args[0]), count,
                                inline_value ? inline_value : static_cast<const T*>(transfer_));
        return {1, 0, 0};
    }

    Reply upload_texture(const Request& request)
    {
        const auto& a = request.args;
        const bool replace = request.op == Op::TexImage2D;
        const auto width = a[replace ? 3 : 4], height = a[replace ? 4 : 5];
        if (!unpack_matches(request, width, height, 1, false, a[6], a[7], replace)) return {};
        const auto* pixels = request.input_size ? transfer_ : nullptr;
        if (replace)
            gl_.TexImage2D(a[0], a[1], a[2], width, height, a[5], a[6], a[7], pixels);
        else
            gl_.TexSubImage2D(a[0], a[1], a[2], a[3], width, height, a[6], a[7], pixels);
        return {1, 0, 0};
    }

    Reply upload_texture_3d(const Request& request)
    {
        const auto& a = request.args;
        const bool replace = request.op == Op::TexImage3D;
        const auto width = a[replace ? 3 : 5], height = a[replace ? 4 : 6], depth = a[replace ? 5 : 7];
        const auto format = a[replace ? 7 : 8], type = a[replace ? 8 : 9];
        if (!unpack_matches(request, width, height, depth, true, format, type, replace)) return {};
        const auto* pixels = request.input_size ? transfer_ : nullptr;
        if (replace)
            gl_.TexImage3D(a[0], a[1], a[2], width, height, depth, a[6], format, type, pixels);
        else
            gl_.TexSubImage3D(a[0], a[1], a[2], a[3], a[4], width, height, depth, format, type, pixels);
        return {1, 0, 0};
    }

    Reply fence_sync(Context& context, GLenum condition, GLbitfield flags)
    {
        // Reserve the all-ones ID for pointers that do not fit the wire format.
        if (next_sync_id_ == UINT32_MAX) {
            if (!context.pending_error) context.pending_error = GL_OUT_OF_MEMORY;
            return {1, 0, 0};
        }
        const auto sync = gl_.FenceSync(condition, flags);
        if (!sync) return {1, 0, 0};
        const auto id = next_sync_id_++;
        context.shared->syncs.emplace(id, SyncObject{sync});
        return {1, id, 0};
    }

    void finish_client_wait(Context& context)
    {
        if (!context.waiting_sync) return;
        const auto found = context.shared->syncs.find(std::exchange(context.waiting_sync, 0));
        auto& sync = found->second;
        if (--sync.waiters == 0 && sync.deleted) {
            gl_.DeleteSync(sync.native);
            context.shared->syncs.erase(found);
        }
    }

    Reply sync_call(Context& context, const Request& request)
    {
        const auto& a = request.args;
        const auto op = request.op;
        const bool continued = op == Op::ContinueClientWaitSync;
        if (op == Op::ClientWaitSync) finish_client_wait(context);
        const auto found = context.shared->syncs.find(a[0]);
        const bool valid = found != context.shared->syncs.end() &&
            (continued ? context.waiting_sync == a[0] : !found->second.deleted);
        if (op == Op::IsSync) return {1, valid && gl_.IsSync(found->second.native), 0};
        if (op == Op::DeleteSync && !a[0]) return {1, 0, 0};
        if (!valid) {
            if (!context.pending_error) context.pending_error = GL_INVALID_VALUE;
            return {1, op == Op::ClientWaitSync || continued ? GL_WAIT_FAILED : 0u, 0};
        }

        auto& sync = found->second;
        switch (op) {
        case Op::DeleteSync:
            sync.deleted = true;
            if (!sync.waiters) {
                gl_.DeleteSync(sync.native);
                context.shared->syncs.erase(found);
            }
            return {1, 0, 0};
        case Op::ClientWaitSync:
        case Op::ContinueClientWaitSync: {
            if (a[2] > kClientWaitSliceNs) return {};
            const auto result = gl_.ClientWaitSync(sync.native, continued ? 0 : a[1], a[2]);
            if (result == GL_TIMEOUT_EXPIRED && a[3]) {
                // DeleteSync invalidates the guest name immediately. Keep a pending
                // client wait's native object alive across the transport slices.
                if (!continued) {
                    context.waiting_sync = a[0];
                    ++sync.waiters;
                }
            } else if (continued) {
                finish_client_wait(context);
            }
            return {1, result, 0};
        }
        case Op::WaitSync:
            gl_.WaitSync(sync.native, a[1], (uint64_t{a[3]} << 32) | a[2]);
            return {1, 0, 0};
        case Op::GetSynciv: {
            const bool want_value = a[2] != 0;
            if (want_value && request.output_capacity < sizeof(GLint)) return {};
            GLsizei length = -1;
            gl_.GetSynciv(sync.native, a[1], want_value, &length, static_cast<GLint*>(transfer_));
            if (length < 0) return {1, 0, 0};
            const bool wrote = want_value && length > 0;
            return {1, wrote ? 2u : 1u, wrote ? uint32_t{sizeof(GLint)} : 0u};
        }
        default: return {};
        }
    }

    Reply create(uint32_t major, uint32_t minor, bool core, uint32_t flags, uint32_t share_id)
    {
        static_assert(kContextDebug == EGL_CONTEXT_OPENGL_DEBUG_BIT_KHR);
        static_assert(kContextForwardCompatible == EGL_CONTEXT_OPENGL_FORWARD_COMPATIBLE_BIT_KHR);
        const auto other = contexts_.find(share_id);
        if (share_id && other == contexts_.end()) return {};
        const EGLContext share = share_id ? other->second.egl : EGL_NO_CONTEXT;
        const bool has_profile = major > 3 || (major == 3 && minor >= 2);
        if (!next_id_ || major > 4 || minor > 9 || (core && !has_profile) ||
            (flags & ~(kContextDebug | kContextForwardCompatible)) ||
            ((flags & kContextForwardCompatible) && major < 3)) return {};

        EGLint attributes[9];
        auto* next = attributes;
        if (major) {
            *next++ = EGL_CONTEXT_MAJOR_VERSION;
            *next++ = static_cast<EGLint>(major);
            *next++ = EGL_CONTEXT_MINOR_VERSION;
            *next++ = static_cast<EGLint>(minor);
        }
        if (has_profile) {
            *next++ = EGL_CONTEXT_OPENGL_PROFILE_MASK;
            *next++ = core ? EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT : EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT;
        }
        if (flags) {
            *next++ = EGL_CONTEXT_FLAGS_KHR;
            *next++ = static_cast<EGLint>(flags);
        }
        *next = EGL_NONE;
        const EGLContext context = egl_.create_context(display_, config_, share, attributes);
        if (context == EGL_NO_CONTEXT) return {};
        const auto id = next_id_++;
        Context entry{};
        entry.egl = context;
        entry.core = core || (flags & kContextForwardCompatible);
        if (share_id) {
            other->second.has_shared_objects = true;
            entry.has_shared_objects = true;
            entry.shared = other->second.shared;
        } else {
            entry.shared = std::make_shared<SharedObjects>();
        }
        contexts_.emplace(id, std::move(entry));
        return {1, id, 0};
    }

    bool share_lists(Context& destination, uint32_t source_id)
    {
        const auto found = contexts_.find(source_id);
        if (found == contexts_.end()) return false;
        auto& source = found->second;
        if (source.shared == destination.shared) return true;
        if (destination.has_shared_objects || !destination.shared->syncs.empty() ||
            !destination.shared->mappings.empty() || !share_contexts_ ||
            !share_contexts_(display_, source.egl, destination.egl)) return false;
        source.has_shared_objects = true;
        destination.has_shared_objects = true;
        destination.shared = source.shared;
        return true;
    }

    bool bind(Context& context, uint32_t width, uint32_t height)
    {
        if (!width || !height || width > kMaxSide || height > kMaxSide) return false;
        if (context.width == width && context.height == height) return select(context);
        const EGLint attrs[] = {EGL_WIDTH, static_cast<EGLint>(width),
                               EGL_HEIGHT, static_cast<EGLint>(height), EGL_NONE};
        const EGLSurface next = egl_.create_pbuffer(display_, config_, attrs);
        if (next == EGL_NO_SURFACE) return false;
        if (!egl_.make_current(display_, next, next, context.egl)) {
            egl_.destroy_surface(display_, next);
            return false;
        }
        const auto previous = context.pbuffer;
        if (previous == EGL_NO_SURFACE) {
            gl_.GetIntegerv(GL_READ_BUFFER, &context.default_read_buffer);
            int major = 0, minor = 0;
            const auto* version = reinterpret_cast<const char*>(gl_.GetString(GL_VERSION));
            if (version) std::sscanf(version, "%d.%d", &major, &minor);
            if (buffer_mapping_ && (major > 4 || (major == 4 && minor >= 2) ||
                                    gl_.has_extension(major, "GL_ARB_map_buffer_alignment"))) {
                GLint alignment = 0;
                gl_.GetIntegerv(GL_MIN_MAP_BUFFER_ALIGNMENT, &alignment);
                if (alignment > 0 && alignment <= 65536 && std::has_single_bit(uint32_t(alignment)))
                    context.map_alignment = alignment;
            }
            context.sampler_objects = gl_.has_sampler_objects(major, minor);
            context.timer_queries = gl_.has_timer_queries(major, minor);
            context.query_objects = major >= 2 && gl_.has_query_objects();
            context.buffer_textures = gl_.TexBuffer && (major > 3 || (major == 3 && minor >= 1) ||
                gl_.has_extension(major, "GL_ARB_texture_buffer_object"));
            context.layered_framebuffer = gl_.FramebufferTexture &&
                (major > 3 || (major == 3 && minor >= 2));
            context.indexed_state = gl_.Enablei && gl_.Disablei && gl_.IsEnabledi && major >= 3;
            context.transform_feedback = gl_.TransformFeedbackVaryings && gl_.BeginTransformFeedback &&
                gl_.EndTransformFeedback && gl_.BindBufferBase && major >= 3;
            context.packed_vertex_attrib = gl_.VertexAttribP3ui &&
                (major > 3 || (major == 3 && minor >= 3) ||
                 gl_.has_extension(major, "GL_ARB_vertex_type_2_10_10_10_rev"));
            context.sync_objects = gl_.FenceSync && gl_.IsSync && gl_.DeleteSync && gl_.ClientWaitSync &&
                gl_.WaitSync && gl_.GetSynciv && gl_.GetInteger64v &&
                (major > 3 || (major == 3 && minor >= 2) || gl_.has_extension(major, "GL_ARB_sync"));
            context.advanced_blend = gl_.BlendEquation && gl_.BlendBarrierKHR &&
                gl_.has_extension(major, "GL_KHR_blend_equation_advanced") &&
                gl_.has_extension(major, "GL_KHR_blend_equation_advanced_coherent");
            context.dual_blend = gl_.BlendColor && gl_.BindFragDataLocation && gl_.BindFragDataLocationIndexed &&
                gl_.GetFragDataLocation && gl_.GetFragDataIndex &&
                (major > 3 || (major == 3 && minor >= 3) || gl_.has_extension(major, "GL_ARB_blend_func_extended"));
            context.instancing = gl_.DrawArraysInstanced && gl_.DrawElementsInstancedBaseVertex &&
                gl_.VertexAttribDivisor && gl_.GetVertexAttribiv && gl_.GetVertexAttribfv && gl_.GetVertexAttribdv &&
                (major > 3 || (major == 3 && minor >= 3) ||
                 (gl_.has_extension(major, "GL_ARB_draw_instanced") && gl_.has_extension(major, "GL_ARB_instanced_arrays") &&
                  gl_.has_extension(major, "GL_ARB_draw_elements_base_vertex")));
            if (!context.core) {
                context.restart_supported = major > 3 || (major == 3 && minor >= 1);
                const auto* extensions = reinterpret_cast<const char*>(gl_.GetString(GL_EXTENSIONS));
                context.fixed_restart_supported = major > 4 || (major == 4 && minor >= 3) ||
                    (extensions && std::strstr(extensions, "GL_ARB_ES3_compatibility"));
            }
        }
        context.pbuffer = next;
        context.width = width;
        context.height = height;
        current_ = context.egl;
        if (previous != EGL_NO_SURFACE) egl_.destroy_surface(display_, previous);
        return true;
    }

    bool select(const Context& context)
    {
        if (current_ == context.egl) return true;
        if (context.pbuffer == EGL_NO_SURFACE ||
            !egl_.make_current(display_, context.pbuffer, context.pbuffer, context.egl)) return false;
        current_ = context.egl;
        return true;
    }

    void destroy(Context& context)
    {
        if (context.waiting_sync && select(context)) finish_client_wait(context);
        if (context.client_buffer && select(context)) gl_.DeleteBuffers(1, &context.client_buffer);
        if (context.shared.use_count() == 1) {
            for (const auto& [pointer, mapping] : context.shared->mappings)
                map_allocations_.erase(mapping.allocation);
            context.shared->mappings.clear();
        }
        if (current_ == context.egl) {
            egl_.make_current(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            current_ = EGL_NO_CONTEXT;
        }
        if (context.pbuffer != EGL_NO_SURFACE) egl_.destroy_surface(display_, context.pbuffer);
        egl_.destroy_context(display_, context.egl);
    }

    Reply mapping_error(Context& context, GLenum error)
    {
        const GLenum previous = gl_.GetError();
        if (!context.pending_error) context.pending_error = previous ? previous : error;
        return {1, 0, 0};
    }

    uint32_t allocate_mapping(uint32_t size, uint32_t alignment)
    {
        const auto align = [alignment](uint32_t offset) { return (offset + alignment - 1) & ~(alignment - 1); };
        uint32_t start = 0;
        for (const auto& [at, end] : map_allocations_) {
            if (start <= at && size <= at - start) break;
            start = align(end);
        }
        if (start > kBufferMapBytes || size > kBufferMapBytes - start) return kBufferMapBytes;
        map_allocations_.emplace(start, start + size);
        return start;
    }

    Reply map_buffer(Context& context, const Request& request)
    {
        if (!buffer_mapping_ || request.input_size || request.output_capacity != sizeof(uint64_t)) return {};
        const auto& a = request.args;
        const GLenum target = a[0];
        uint64_t offset = uint64_t(a[2]) << 32 | a[1];
        uint64_t length = uint64_t(a[4]) << 32 | a[3];
        GLbitfield access = a[5];
        if (request.op == Op::MapBuffer) {
            access = a[1] == GL_READ_ONLY ? GL_MAP_READ_BIT : a[1] == GL_WRITE_ONLY ? GL_MAP_WRITE_BIT :
                     a[1] == GL_READ_WRITE ? GL_MAP_READ_BIT | GL_MAP_WRITE_BIT : 0;
            if (!access) return mapping_error(context, GL_INVALID_ENUM);
            GLint size = -1;
            gl_.GetBufferParameteriv(target, GL_BUFFER_SIZE, &size);
            if (size < 0) return {1, 0, 0};
            offset = 0;
            length = size;
        }
        constexpr GLbitfield discard = GL_MAP_INVALIDATE_RANGE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT;
        constexpr GLbitfield allowed = GL_MAP_READ_BIT | GL_MAP_WRITE_BIT | discard |
                                       GL_MAP_FLUSH_EXPLICIT_BIT | GL_MAP_UNSYNCHRONIZED_BIT;
        if ((access & ~allowed) || offset > kTransferBytes || length > kTransferBytes - offset)
            return mapping_error(context, GL_INVALID_VALUE);
        if (!length || !(access & (GL_MAP_READ_BIT | GL_MAP_WRITE_BIT)) ||
            ((access & GL_MAP_READ_BIT) && (access & (discard | GL_MAP_UNSYNCHRONIZED_BIT))) ||
            ((access & GL_MAP_FLUSH_EXPLICIT_BIT) && !(access & GL_MAP_WRITE_BIT)))
            return mapping_error(context, GL_INVALID_OPERATION);

        const auto alignment = context.map_alignment;
        const uint32_t prefix = offset % alignment;
        const uint32_t allocation = allocate_mapping(prefix + length, alignment);
        if (allocation == kBufferMapBytes) return mapping_error(context, GL_OUT_OF_MEMORY);
        // Guest and native mappings occupy separate memory. Preserve unwritten
        // bytes unless the client permits discarding them. On this path Mesa
        // needs read access to the old data and may have to wait for the GPU.
        const bool preserve = (access & discard) == 0;
        const auto native_access = preserve ? ((access | GL_MAP_READ_BIT) & ~GL_MAP_UNSYNCHRONIZED_BIT) : access;
        void* native = gl_.MapBufferRange(target, offset, length, native_access);
        if (!native) {
            map_allocations_.erase(allocation);
            return {1, 0, 0};
        }
        const uint32_t start = allocation + prefix;
        if (preserve) std::memcpy(buffer_maps_ + start, native, length);
        release_mapping(context, native, false);
        context.shared->mappings.emplace(native, BufferMapping{allocation, start, uint32_t(length), access});
        return {1, start + 1, sizeof(uint64_t)};
    }

    void* bound_map_pointer(GLenum target)
    {
        void* native = nullptr;
        gl_.GetBufferPointerv(target, GL_BUFFER_MAP_POINTER, &native);
        return native;
    }

    void release_mapping(Context& context, void* native, bool write)
    {
        const auto it = context.shared->mappings.find(native);
        if (it == context.shared->mappings.end()) return;
        const auto& mapping = it->second;
        if (write && (mapping.access & (GL_MAP_WRITE_BIT | GL_MAP_FLUSH_EXPLICIT_BIT)) == GL_MAP_WRITE_BIT)
            std::memcpy(native, buffer_maps_ + mapping.start, mapping.length);
        map_allocations_.erase(mapping.allocation);
        context.shared->mappings.erase(it);
    }

    Reply unmap_buffer(Context& context, GLenum target)
    {
        if (!buffer_mapping_) return {};
        void* native = bound_map_pointer(target);
        release_mapping(context, native, true);
        const auto success = gl_.UnmapBuffer(target);
        return {1, native && success, 0};
    }

    Reply flush_buffer_mapping(Context& context, const Request& request)
    {
        if (!buffer_mapping_) return {};
        const auto& a = request.args;
        const uint64_t offset = uint64_t(a[2]) << 32 | a[1];
        const uint64_t length = uint64_t(a[4]) << 32 | a[3];
        if (offset > kTransferBytes || length > kTransferBytes - offset) return mapping_error(context, GL_INVALID_VALUE);
        void* native = bound_map_pointer(a[0]);
        const auto it = context.shared->mappings.find(native);
        if (it != context.shared->mappings.end() && (it->second.access & GL_MAP_FLUSH_EXPLICIT_BIT)) {
            const auto& mapping = it->second;
            if (offset > mapping.length || length > mapping.length - offset) return mapping_error(context, GL_INVALID_VALUE);
            std::memcpy(static_cast<char*>(native) + offset, buffer_maps_ + mapping.start + offset, length);
        }
        gl_.FlushMappedBufferRange(a[0], offset, length);
        return {1, 0, 0};
    }

    Reply get_buffer_pointer(Context& context, const Request& request)
    {
        if (!buffer_mapping_ || request.output_capacity != sizeof(uint64_t)) return {};
        void* native = nullptr;
        const auto result = checked_query(context, request, sizeof(uint64_t), [&] {
            gl_.GetBufferPointerv(request.args[0], request.args[1], &native);
        });
        if (!result.output_size) return result;
        const auto it = context.shared->mappings.find(native);
        return {1, it == context.shared->mappings.end() ? 0 : it->second.start + 1, result.output_size};
    }

    template<typename T>
    Reply buffer_parameter(Context& context, const Request& request, void (*get)(GLenum, GLenum, T*))
    {
        if (!buffer_mapping_) return {};
        const auto target = request.args[0], name = request.args[1];
        return checked_query(context, request, sizeof(T), [&] {
            auto* value = static_cast<T*>(transfer_);
            get(target, name, value);
            if (name != GL_BUFFER_ACCESS && name != GL_BUFFER_ACCESS_FLAGS) return;
            const auto it = context.shared->mappings.find(bound_map_pointer(target));
            if (it == context.shared->mappings.end()) return;
            const auto access = it->second.access;
            if (name == GL_BUFFER_ACCESS_FLAGS) *value = access;
            else if (!(access & GL_MAP_READ_BIT)) *value = GL_WRITE_ONLY;
        });
    }

    Reply delete_buffers(Context& context, const Request& request)
    {
        const auto count = request.args[0];
        if (count > kTransferBytes / sizeof(GLuint) || request.input_size != count * sizeof(GLuint)) return {};
        const auto* names = static_cast<const GLuint*>(transfer_);
        for (uint32_t i = 0; i < count && !context.shared->mappings.empty(); ++i) {
            void* native = nullptr;
            if (gl_.IsBuffer(names[i])) gl_.GetNamedBufferPointerv(names[i], GL_BUFFER_MAP_POINTER, &native);
            release_mapping(context, native, true);
        }
        gl_.DeleteBuffers(count, names);
        return {1, 0, 0};
    }

    void redefine_buffer(Context& context, GLenum target, GLsizeiptr size, const void* data, GLenum usage)
    {
        void* previous = context.shared->mappings.empty() ? nullptr : bound_map_pointer(target);
        gl_.BufferData(target, size, data, usage);
        if (previous && previous != bound_map_pointer(target)) release_mapping(context, previous, false);
    }

    template<typename T>
    static void clear_buffer(const uint32_t* args, void (*clear)(GLenum, GLint, const T*))
    {
        const T values[] = {std::bit_cast<T>(args[2]), std::bit_cast<T>(args[3]),
                            std::bit_cast<T>(args[4]), std::bit_cast<T>(args[5])};
        clear(args[0], std::bit_cast<GLint>(args[1]), values);
    }

    Reply read_pixels(const Request& request, GLint x, GLint y, uint32_t width, uint32_t height, GLenum format, GLenum type)
    {
        GLint row_length = 0, alignment = 0, skip_rows = 0, skip_pixels = 0, buffer = 0;
        gl_.GetIntegerv(GL_PACK_ROW_LENGTH, &row_length);
        gl_.GetIntegerv(GL_PACK_ALIGNMENT, &alignment);
        gl_.GetIntegerv(GL_PACK_SKIP_ROWS, &skip_rows);
        gl_.GetIntegerv(GL_PACK_SKIP_PIXELS, &skip_pixels);
        gl_.GetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
        uint32_t size = 0;
        const UnpackLayout pack{static_cast<uint32_t>(row_length), 0, static_cast<uint32_t>(alignment)};
        if (skip_rows || skip_pixels || buffer || !image_span(width, height, 1, read_pixel_size(format, type), pack, size) ||
            size > request.output_capacity) return {};
        std::memset(transfer_, 0, size);
        gl_.ReadPixels(x, y, width, height, format, type, transfer_);
        return {1, 0, size};
    }

    struct ReadExtent {
        GLint width, height, depth;
        GLint skip_columns = 0, skip_rows = 0;
        GLint columns = width, rows = height;
    };

    template<typename Extent, typename Read>
    Reply packed_readback(Context& context, const Request& request, GLenum format, GLenum type,
                          bool layered, Extent extent, Read read)
    {
        const auto& a = request.args;
        const auto pointer_or_offset = uint64_t(a[7]) << 32 | a[6];
        GLint pack_buffer = 0;
        gl_.GetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack_buffer);
        if (pack_buffer || !pointer_or_offset) {
            // In buffer mode the native API checks the offset and buffer size.
            read(pack_buffer ? INT32_MAX : 0, pack_buffer ? reinterpret_cast<void*>(pointer_or_offset) : nullptr);
            return {1, 0, 0};
        }

        const GLenum previous = gl_.GetError();
        if (!context.pending_error) context.pending_error = previous;
        const auto [width, height, depth, skip_columns, skip_rows, columns, read_rows] = extent();
        const GLenum extent_error = gl_.GetError();
        if (extent_error) {
            if (!context.pending_error) context.pending_error = extent_error;
            return {1, 0, 0};
        }

        const auto pixel_bytes = texture_pixel_bytes(format, type);
        if (columns <= 0 || read_rows <= 0 || depth <= 0 || !pixel_bytes) {
            // Let GL validate unknown formats, levels and empty images.
            read(0, transfer_);
            return {1, 0, 0};
        }

        constexpr GLenum fields[] = {GL_PACK_ROW_LENGTH, GL_PACK_IMAGE_HEIGHT, GL_PACK_ALIGNMENT,
                                      GL_PACK_SKIP_PIXELS, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_IMAGES};
        const GLint tight[] = {0, 0, 1, 0, 0, 0};
        GLint state[std::size(fields)]{};
        for (size_t i = 0; i < std::size(fields); ++i) gl_.GetIntegerv(fields[i], &state[i]);
        const UnpackLayout pack{uint32_t(state[0]), layered ? uint32_t(state[1]) : 0, uint32_t(state[2]),
                                uint32_t(state[3]), uint32_t(state[4]), layered ? uint32_t(state[5]) : 0};
        PixelRows rows{};
        uint32_t footprint = 0, size = 0;
        if (!image_span(width, height, depth, pixel_bytes, pack, footprint, &rows) ||
            !image_span(columns, read_rows, depth, pixel_bytes, {.alignment = 1}, size) || size > request.output_capacity) {
            if (!context.pending_error) context.pending_error = GL_INVALID_OPERATION;
            return {1, 0, 0};
        }
        rows.offset += skip_rows * rows.row_stride + skip_columns * pixel_bytes;
        rows.row_bytes = columns * pixel_bytes;
        rows.rows = read_rows;

        for (size_t i = 0; i < std::size(fields); ++i)
            if (state[i] != tight[i]) gl_.PixelStorei(fields[i], tight[i]);
        read(static_cast<GLsizei>(size), transfer_);
        const GLenum error = gl_.GetError();
        for (size_t i = 0; i < std::size(fields); ++i)
            if (state[i] != tight[i]) gl_.PixelStorei(fields[i], state[i]);
        if (error) {
            if (!context.pending_error) context.pending_error = error;
            return {1, 0, 0};
        }
        std::memcpy(static_cast<char*>(transfer_) + kTransferBytes, &rows, sizeof(rows));
        return {1, 0, size};
    }

    Reply read_pixels_packed(Context& context, const Request& request)
    {
        const auto& a = request.args;
        GLint x = a[0], y = a[1], width = a[2], height = a[3];
        const auto extent = [&] {
            ReadExtent result{width, height, 1};
            GLint framebuffer = 0;
            gl_.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &framebuffer);
            if (framebuffer || width < 0 || height < 0) return result;
            // Mesa leaves pixels outside the drawable untouched. Return only
            // the part it writes so those pixels stay untouched in the guest.
            const auto clip = [](GLint& origin, GLint& length, GLint bound) {
                const int64_t start = std::clamp<int64_t>(origin, 0, bound);
                const int64_t end = std::clamp<int64_t>(int64_t(origin) + length, start, bound);
                const auto skip = GLint(std::min<int64_t>(start - origin, length));
                origin = start;
                length = end - start;
                return std::max(0, skip);
            };
            result.skip_columns = clip(x, width, context.width);
            result.skip_rows = clip(y, height, context.height);
            result.columns = width;
            result.rows = height;
            return result;
        };
        return packed_readback(context, request, a[4], a[5], false, extent, [&](GLsizei bytes, void* pixels) {
            gl_.ReadnPixelsARB(x, y, width, height, a[4], a[5], bytes, pixels);
        });
    }

    Reply get_tex_image(Context& context, const Request& request)
    {
        const auto& a = request.args;
        const auto target = a[0];
        const bool layered = target == GL_TEXTURE_3D || target == GL_TEXTURE_2D_ARRAY ||
                             target == GL_TEXTURE_CUBE_MAP_ARRAY;
        const auto extent = [&] {
            std::array<GLint, 3> size{0, 1, 1};
            gl_.GetTexLevelParameteriv(target, a[1], GL_TEXTURE_WIDTH, &size[0]);
            if (target != GL_TEXTURE_1D) gl_.GetTexLevelParameteriv(target, a[1], GL_TEXTURE_HEIGHT, &size[1]);
            if (layered) gl_.GetTexLevelParameteriv(target, a[1], GL_TEXTURE_DEPTH, &size[2]);
            return ReadExtent{size[0], size[1], size[2]};
        };
        return packed_readback(context, request, a[2], a[3], layered, extent, [&](GLsizei bytes, void* pixels) {
            gl_.GetnTexImageARB(target, a[1], a[2], a[3], bytes, pixels);
        });
    }

    Reply present(const Request& request, const Context& context)
    {
        GLint read_framebuffer = 0;
        gl_.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_framebuffer);
        if (read_framebuffer) gl_.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        GLint read_buffer = GL_NONE;
        gl_.GetIntegerv(GL_READ_BUFFER, &read_buffer);
        if (read_buffer != context.default_read_buffer) gl_.ReadBuffer(context.default_read_buffer);
        constexpr GLenum pack[] = {GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS};
        GLint earlier_pack[std::size(pack)];
        for (size_t n = 0; n < std::size(pack); ++n) {
            gl_.GetIntegerv(pack[n], &earlier_pack[n]);
            gl_.PixelStorei(pack[n], n == 0 ? 1 : 0);
        }
        GLint pack_buffer = 0;
        gl_.GetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack_buffer);
        if (pack_buffer) gl_.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        const uint32_t size = context.width * context.height * 4;
        if (size <= request.output_capacity) {
            std::memset(transfer_, 0, size);
            gl_.ReadPixels(0, 0, context.width, context.height, GL_BGRA, GL_UNSIGNED_BYTE, transfer_);
        }
        if (pack_buffer) gl_.BindBuffer(GL_PIXEL_PACK_BUFFER, pack_buffer);
        for (size_t n = 0; n < std::size(pack); ++n) gl_.PixelStorei(pack[n], earlier_pack[n]);
        if (read_buffer != context.default_read_buffer) gl_.ReadBuffer(read_buffer);
        if (read_framebuffer) gl_.BindFramebuffer(GL_READ_FRAMEBUFFER, read_framebuffer);
        return size <= request.output_capacity ? Reply{1, 0, size} : Reply{};
    }

    const Egl& egl_;
    using ShareContexts = EGLBoolean(EGLAPIENTRY *)(EGLDisplay, EGLContext, EGLContext);
    const ShareContexts share_contexts_ = egl_.symbol<ShareContexts>("pntEglShareLists");
    OpenGL gl_;
    const bool fixed_function_ = gl_.has_fixed_function();
    void* transfer_;
    char* buffer_maps_;
    const bool buffer_mapping_ = buffer_maps_ != MAP_FAILED && gl_.MapBufferRange && gl_.UnmapBuffer &&
        gl_.FlushMappedBufferRange && gl_.GetBufferPointerv && gl_.GetNamedBufferPointerv &&
        gl_.GetBufferParameteri64v && gl_.IsBuffer;
    const bool unsigned_uniforms_ = gl_.Uniform1uiv && gl_.Uniform2uiv && gl_.Uniform3uiv && gl_.Uniform4uiv;
    std::map<uint32_t, uint32_t> map_allocations_;
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLConfig config_ = nullptr;
    EGLContext current_ = EGL_NO_CONTEXT;
    std::unordered_map<uint32_t, Context> contexts_;
    uint32_t next_id_ = 1;
    uint32_t next_sync_id_ = 1;
};

int serve(int socket, void* transfer, void* buffer_maps)
{
    setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1);
    void* library = dlopen("libEGL_pnt_zink.so", RTLD_LOCAL | RTLD_NOW);
    if (!library) {
        dprintf(STDERR_FILENO, "[opengl] %s\n", dlerror());
        return 1;
    }
    const Egl egl(library);
    if (!egl.usable(true)) return 1;
    Renderer renderer(egl, transfer, buffer_maps);
    if (!renderer.open()) {
        dprintf(STDERR_FILENO, "[opengl] could not initialize Zink EGL (0x%x)\n", egl.get_error());
        return 1;
    }
    for (Request request{};;) {
        const auto size = recv(socket, &request, sizeof(request), MSG_TRUNC);
        if (size < 0 && errno == EINTR) continue;
        if (size != sizeof(request)) return size != 0;
        const Reply reply = renderer.call(request);
        ssize_t sent;
        do sent = send(socket, &reply, sizeof(reply), MSG_NOSIGNAL);
        while (sent < 0 && errno == EINTR);
        if (sent != sizeof(reply)) return 1;
    }
}
}

int PntOhosZinkRun(int socket, int memory_fd)
{
    void* transfer = mmap(nullptr, pntgl::kTransferMappingBytes, PROT_READ | PROT_WRITE, MAP_SHARED, memory_fd, 0);
    if (transfer == MAP_FAILED) {
        close(memory_fd);
        return 1;
    }
    void* buffer_maps = mmap(nullptr, pntgl::kBufferMapBytes, PROT_READ | PROT_WRITE, MAP_SHARED, memory_fd,
                             pntgl::kBufferMapFileOffset);
    close(memory_fd);
    const int status = serve(socket, transfer, buffer_maps);
    if (buffer_maps != MAP_FAILED) munmap(buffer_maps, pntgl::kBufferMapBytes);
    munmap(transfer, pntgl::kTransferMappingBytes);
    return status;
}
