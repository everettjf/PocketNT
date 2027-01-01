// SPDX-License-Identifier: GPL-3.0-or-later
// pntgpu on OpenGL 3.3, for computers whose GPU has no Vulkan. It speaks the protocol of driver/common/protocol.hpp as driver/gpu
// does, and takes shaders through the same translator (driver/gpu/dxbc.cpp), then SPIRV-Cross to GLSL.
//
// Experimental and incomplete: one 2D 8-bit render target, vertex and pixel shaders, 2D textures. Commands it does not know are
// named once in the log and skipped. Not built unless asked for (linux/desktop/CMakeLists.txt).
//
// Test: tests/linux/gpu_gl_test.cpp.
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include <spirv_cross/spirv_cross_c.h>
#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../common/protocol.hpp"
#include "../gpu/dxbc.hpp"

using namespace gpu;

static Header* g_header;
static bool g_probe;

static void wake(volatile u32* at) { syscall(SYS_futex, at, FUTEX_WAKE, INT32_MAX, nullptr, nullptr, 0); }

[[noreturn]] static void die(const char* why) {
    if (g_probe) { printf("no: %s\n", why); fflush(stdout); _exit(1); }
    fprintf(stderr, "[gpu-gl] %s\n", why);
    if (g_header) {
        g_header->lost = 1;
        g_header->ready = 1;
        wake(&g_header->ready);
        g_header->completed = g_header->completed + 1;
        wake(&g_header->completed);
    }
    _exit(1);
}

static void init_gl() {
    auto getDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (!getDisplay) die("no eglGetPlatformDisplayEXT");
    EGLDisplay dpy = getDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, nullptr, nullptr)) die("eglInitialize");
    if (!eglBindAPI(EGL_OPENGL_API)) die("eglBindAPI");
    const EGLint attrs[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3,
                            EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attrs);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) die("no GL 3.3 context");
    glClipControl(GL_UPPER_LEFT, GL_ZERO_TO_ONE);
}

// ---- arenas: plain shared memory. GL cannot share its own buffers with another process. ----

struct Arena { u8* map; u64 size; };
static std::mutex g_mu;
static Arena g_arenas[1024];
static u32 g_arena_count;

static void socket_thread() {
    for (;;) {
        ArenaRequest q;
        ssize_t n;
        do n = recv(kSocketFd, &q, sizeof q, 0); while (n < 0 && errno == EINTR);
        if (n != sizeof q) _exit(0);
        u32 number = 0;
        int fd = memfd_create("pnt-arena", MFD_CLOEXEC);
        if (fd >= 0 && q.size && ftruncate(fd, off_t(q.size)) == 0) {
            void* m = mmap(nullptr, q.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            std::lock_guard lk(g_mu);
            if (m != MAP_FAILED && g_arena_count < 1023) {
                number = ++g_arena_count;  // 0 means none
                g_arenas[number] = {static_cast<u8*>(m), q.size};
            }
        }
        msghdr m{};
        iovec io{&number, sizeof number};
        m.msg_iov = &io;
        m.msg_iovlen = 1;
        alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int))];
        if (number) {
            m.msg_control = ctl;
            m.msg_controllen = sizeof ctl;
            cmsghdr* c = CMSG_FIRSTHDR(&m);
            c->cmsg_level = SOL_SOCKET;
            c->cmsg_type = SCM_RIGHTS;
            c->cmsg_len = CMSG_LEN(sizeof(int));
            memcpy(CMSG_DATA(c), &fd, sizeof fd);
        }
        if (sendmsg(kSocketFd, &m, MSG_NOSIGNAL) < 0) _exit(0);
        if (fd >= 0) close(fd);
    }
}

// ---- images and render target views ----

struct Image { GLuint tex; u32 width, height, mips; bool bgra, depth = false, stencil = false; };
struct Buffer { Place at; u32 size; };
static std::unordered_map<u32, Buffer> g_buffers;
struct View { u32 image, mip; };
static std::unordered_map<u32, Image> g_images;
static std::unordered_map<u32, View> g_views;
static GLuint g_fbo, g_depth_fbo;
static std::set<u32> g_skipped;

static void attach_depth(const Image& im, u32 mip) {
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, im.stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, im.tex, GLint(mip));
}

static bool attach(const Image& im, u32 mip) {
    if (im.depth) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, im.tex, GLint(mip));
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

static u32 level(u32 size, u32 mip) { return size >> mip ? size >> mip : 1; }

// The bytes at a place, if all of them are inside its arena. Arenas are never taken away.
static u8* memory(Place p, u64 bytes) {
    std::lock_guard lk(g_mu);
    if (!p.arena || p.arena > g_arena_count || p.offset + bytes > g_arenas[p.arena].size) return nullptr;
    return g_arenas[p.arena].map + p.offset;
}

static void transfer(const TransferCmd& c, bool up) {
    auto i = g_images.find(c.image);
    if (i == g_images.end() || i->second.depth) return;
    const Image& im = i->second;
    const u32 pitch = c.row_pitch ? c.row_pitch : c.w * 4;
    if (c.mip >= im.mips || c.layer || c.z || c.d != 1 || !c.w || !c.h || (pitch & 3) || pitch < c.w * 4ull ||
        u64(c.x) + c.w > level(im.width, c.mip) || u64(c.y) + c.h > level(im.height, c.mip))
        return;
    u8* at = memory(c.at, u64(pitch) * (c.h - 1) + u64(c.w) * 4);
    if (!at) return;
    const GLenum order = im.bgra ? GL_BGRA : GL_RGBA;
    if (up) {
        glBindTexture(GL_TEXTURE_2D, im.tex);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, GLint(pitch / 4));
        glTexSubImage2D(GL_TEXTURE_2D, GLint(c.mip), GLint(c.x), GLint(c.y), GLsizei(c.w), GLsizei(c.h), order, GL_UNSIGNED_BYTE, at);
    } else if (attach(im, c.mip)) {
        glPixelStorei(GL_PACK_ROW_LENGTH, GLint(pitch / 4));
        glReadPixels(GLint(c.x), GLint(c.y), GLsizei(c.w), GLsizei(c.h), order, GL_UNSIGNED_BYTE, at);
    }
}

static void copy_image(const CopyImageCmd& c) {
    auto to = g_images.find(c.to), from = g_images.find(c.from);
    if (to == g_images.end() || from == g_images.end() || c.to_layer || c.from_layer || c.z || c.fz || c.d != 1) return;
    glCopyImageSubData(from->second.tex, GL_TEXTURE_2D, GLint(c.from_mip), GLint(c.fx), GLint(c.fy), 0, to->second.tex,
                       GL_TEXTURE_2D, GLint(c.to_mip), GLint(c.x), GLint(c.y), 0, GLsizei(c.w), GLsizei(c.h), 1);
}

// Nothing on the GPU writes to a buffer yet, so the processor copies, in the order of the commands.
static void copy_buffer(const CopyBufferCmd& c) {
    auto to = g_buffers.find(c.to), from = g_buffers.find(c.from);
    if (to == g_buffers.end() || u64(c.to_offset) + c.bytes > to->second.size) return;
    Place src = c.place;
    if (c.from) {
        if (from == g_buffers.end() || u64(c.from_offset) + c.bytes > from->second.size) return;
        src = {from->second.at.arena, from->second.at.offset + c.from_offset};
    }
    u8* s = memory(src, c.bytes);
    u8* d = memory({to->second.at.arena, to->second.at.offset + c.to_offset}, c.bytes);
    if (s && d) memmove(d, s, c.bytes);
}

static void create_depth(const ImageCmd& c) {
    Image im{0, c.width, c.height, c.mips ? c.mips : 1, false, true, false};
    GLenum internal = 0, format = GL_DEPTH_COMPONENT, type = GL_FLOAT;
    switch (c.format) {  // DXGI, typeless and depth
    case 19: case 20: internal = GL_DEPTH32F_STENCIL8, format = GL_DEPTH_STENCIL, type = GL_FLOAT_32_UNSIGNED_INT_24_8_REV, im.stencil = true; break;
    case 39: case 40: internal = GL_DEPTH_COMPONENT32F; break;
    case 44: case 45: internal = GL_DEPTH24_STENCIL8, format = GL_DEPTH_STENCIL, type = GL_UNSIGNED_INT_24_8, im.stencil = true; break;
    case 53: case 55: internal = GL_DEPTH_COMPONENT16; break;
    default: fprintf(stderr, "[gpu-gl] depth format %u is not done yet\n", c.format); return;
    }
    glGenTextures(1, &im.tex);
    glBindTexture(GL_TEXTURE_2D, im.tex);
    for (u32 m = 0; m < im.mips; ++m)
        glTexImage2D(GL_TEXTURE_2D, GLint(m), GLint(internal), GLsizei(level(c.width, m)), GLsizei(level(c.height, m)), 0, format, type, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, GLint(im.mips - 1));
    g_images[c.id] = im;
}

static void create_image(const ImageCmd& c) {
    if ((c.bind & 0x40) && c.dimension == 2 && c.samples <= 1 && c.layers <= 1) return create_depth(c);
    const bool rgba = c.format >= 27 && c.format <= 29;  // DXGI R8G8B8A8
    const bool bgra = c.format >= 87 && c.format <= 93;  // DXGI B8G8R8A8 and X8
    if ((!rgba && !bgra) || c.dimension != 2 || c.samples > 1) {
        fprintf(stderr, "[gpu-gl] image skipped: format %u, dimension %u, samples %u\n", c.format, c.dimension, c.samples);
        return;
    }
    if (c.layers > 1) { fprintf(stderr, "[gpu-gl] image arrays are not done yet\n"); return; }
    Image im{0, c.width, c.height, c.mips ? c.mips : 1, bgra};
    glGenTextures(1, &im.tex);
    glBindTexture(GL_TEXTURE_2D, im.tex);
    for (u32 m = 0; m < im.mips; ++m)
        glTexImage2D(GL_TEXTURE_2D, GLint(m), GL_RGBA8, GLsizei(level(c.width, m)), GLsizei(level(c.height, m)), 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, GLint(im.mips - 1));
    g_images[c.id] = im;
}

static void clear_target(const ClearCmd& c) {
    auto v = g_views.find(c.view);
    if (v == g_views.end()) return;
    glColorMask(1, 1, 1, 1);  // a clear is not blended or masked
    glDisable(GL_SCISSOR_TEST);
    auto i = g_images.find(v->second.image);
    if (i == g_images.end() || !attach(i->second, v->second.mip)) return;
    glClearBufferfv(GL_COLOR, 0, c.f);
}

static void present(const PresentCmd& c) {
    auto i = g_images.find(c.image);
    if (i == g_images.end() || !c.width || !c.height || (c.pitch & 3)) return;
    const u64 bytes = u64(c.pitch) * (c.height - 1) + u64(c.width) * 4;
    std::lock_guard lk(g_mu);
    if (!c.to.arena || c.to.arena > g_arena_count || c.to.offset + bytes > g_arenas[c.to.arena].size) return;
    if (c.width > i->second.width || c.height > i->second.height || c.pitch < c.width * 4 || !attach(i->second, 0)) return;
    glPixelStorei(GL_PACK_ROW_LENGTH, GLint(c.pitch / 4));
    glReadPixels(0, 0, GLsizei(c.width), GLsizei(c.height), i->second.bgra ? GL_BGRA : GL_RGBA, GL_UNSIGNED_BYTE,
                 g_arenas[c.to.arena].map + c.to.offset);
}

#include "draw.hpp"

static void run(const Command* c) {
    auto as = [c]<class T>(T*) -> const T& { return *static_cast<const T*>(c); };
    switch (c->op) {
    case Op::Pad: break;
    case Op::Flush: {
        const u32 serial = as((FlushCmd*)0).serial;
        glFinish();  // simple and slow; fences come later
        g_header->submitted = serial;
        __atomic_store_n(&g_header->completed, serial, __ATOMIC_SEQ_CST);
        if (g_header->waiting) wake(&g_header->completed);
        break;
    }
    case Op::CreateImage: create_image(as((ImageCmd*)0)); break;
    case Op::DestroyImage: {
        auto i = g_images.find(as((ObjectCmd*)0).id);
        if (i != g_images.end()) { glDeleteTextures(1, &i->second.tex); g_images.erase(i); }
        break;
    }
    case Op::ImageUpload: transfer(as((TransferCmd*)0), true); break;
    case Op::ImageReadback: transfer(as((TransferCmd*)0), false); break;
    case Op::CopyImage: copy_image(as((CopyImageCmd*)0)); break;
    case Op::CreateBuffer: {
        const BufferCmd& b = as((BufferCmd*)0);
        g_buffers[b.id] = {b.at, b.size_bytes};
        break;
    }
    case Op::MoveBuffer: {
        const BufferCmd& b = as((BufferCmd*)0);
        auto i = g_buffers.find(b.id);
        if (i != g_buffers.end()) i->second = {b.at, b.size_bytes ? b.size_bytes : i->second.size};
        break;
    }
    case Op::DestroyBuffer: g_buffers.erase(as((ObjectCmd*)0).id); break;
    case Op::CopyBuffer: copy_buffer(as((CopyBufferCmd*)0)); break;
    case Op::CreateView: {
        const ViewCmd& v = as((ViewCmd*)0);
        if (v.kind != ViewKind::Uav) g_views[v.id] = {v.resource, v.mip};
        auto i = g_images.find(v.resource);
        if (v.kind == ViewKind::Texture && i != g_images.end() && (v.format == 88 || v.format == 92 || v.format == 93)) {
            glBindTexture(GL_TEXTURE_2D, i->second.tex);  // X8: there is no alpha
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
        }
        break;
    }
    case Op::ClearTarget: clear_target(as((ClearCmd*)0)); break;
    case Op::CreateShader: create_shader(as((ShaderCmd*)0)); break;
    case Op::DestroyShader: break;  // programs are kept by these numbers
    case Op::CreateLayout: {
        const LayoutCmd& l = as((LayoutCmd*)0);
        const LayoutElement* e = reinterpret_cast<const LayoutElement*>(&l + 1);
        if (sizeof l + u64(l.count) * sizeof *e <= l.size) g_layouts[l.id].assign(e, e + l.count);
        break;
    }
    case Op::DestroyLayout: break;
    case Op::Shader: {
        const ObjectCmd& o = as((ObjectCmd*)0);
        if (o.value < 6) g_state.shader[o.value] = o.id;
        break;
    }
    case Op::Layout: g_state.layout = as((ObjectCmd*)0).id; break;
    case Op::Topology: g_state.topology = as((ObjectCmd*)0).id; break;
    case Op::Targets: g_state.target = as((TargetsCmd*)0).target[0], g_state.depth_view = as((TargetsCmd*)0).depth; break;
    case Op::Context: context(as((ContextCmd*)0)); break;
    case Op::CreateDepth: g_depths[as((DepthCmd*)0).id] = as((DepthCmd*)0); break;
    case Op::DestroyDepth: g_depths.erase(as((ObjectCmd*)0).id); break;
    case Op::DepthState: g_state.depth = as((ObjectCmd*)0).id, g_state.stencil_ref = as((ObjectCmd*)0).value; break;
    case Op::CreateRaster: g_rasters[as((RasterCmd*)0).id] = as((RasterCmd*)0); break;
    case Op::DestroyRaster: g_rasters.erase(as((ObjectCmd*)0).id); break;
    case Op::Raster: g_state.raster = as((ObjectCmd*)0).id; break;
    case Op::Scissors: g_state.scissors = as((ScissorsCmd*)0); break;
    case Op::ClearDepth: clear_depth(as((ClearCmd*)0)); break;
    case Op::Viewports: g_state.viewports = as((ViewportsCmd*)0); break;
    case Op::VertexBuffers: {
        const VertexBuffersCmd& v = as((VertexBuffersCmd*)0);
        if (u64(v.start) + v.count <= 32) memcpy(g_state.vertex + v.start, &v + 1, v.count * sizeof(VertexBuffer));
        break;
    }
    case Op::IndexBuffer: {
        const IndexBufferCmd& i = as((IndexBufferCmd*)0);
        g_state.index = i.buffer, g_state.index_format = i.format, g_state.index_offset = i.offset;
        break;
    }
    case Op::Constants: {
        const BindCmd& b = as((BindCmd*)0);
        const u32* ids = reinterpret_cast<const u32*>(&b + 1);
        for (u32 i = 0; i < b.count && b.stage < 6 && b.start + i < 16; ++i) {
            g_state.constants[b.stage][b.start + i] = ids[i];
            g_state.constants_at[b.stage][b.start + i] = b.parts ? ids[b.count + i] : 0;
        }
        break;
    }
    case Op::CreateSampler: create_sampler(as((SamplerCmd*)0)); break;
    case Op::DestroySampler: {
        auto s = g_samplers.find(as((ObjectCmd*)0).id);
        if (s != g_samplers.end()) { glDeleteSamplers(1, &s->second); g_samplers.erase(s); }
        break;
    }
    case Op::CreateBlend: g_blends[as((BlendCmd*)0).id] = as((BlendCmd*)0); break;
    case Op::DestroyBlend: g_blends.erase(as((ObjectCmd*)0).id); break;
    case Op::Blend: g_state.blend = as((BlendStateCmd*)0); break;
    case Op::Textures:
    case Op::Samplers: {
        const BindCmd& b = as((BindCmd*)0);
        const u32* ids = reinterpret_cast<const u32*>(&b + 1);
        auto& to = c->op == Op::Textures ? g_state.textures : g_state.samplers;
        for (u32 i = 0; i < b.count && b.stage < 6 && b.start + i < 16; ++i) to[b.stage][b.start + i] = ids[i];
        break;
    }
    case Op::Draw: draw(as((DrawCmd*)0), false); break;
    case Op::DrawIndexed: draw(as((DrawCmd*)0), true); break;
    case Op::Present: present(as((PresentCmd*)0)); break;
    default:
        if (g_skipped.insert(u32(c->op)).second) fprintf(stderr, "[gpu-gl] command %u is not done yet\n", u32(c->op));
    }
}

[[noreturn]] static void ring_loop(u8* ring) {
    u32 tail = g_header->tail;
    for (;;) {
        u32 head = __atomic_load_n(&g_header->head, __ATOMIC_ACQUIRE);
        while (head == tail) {
            __atomic_store_n(&g_header->sleeping, 1u, __ATOMIC_SEQ_CST);
            head = __atomic_load_n(&g_header->head, __ATOMIC_SEQ_CST);
            if (head != tail) break;
            syscall(SYS_futex, &g_header->sleeping, FUTEX_WAIT, 1, nullptr, nullptr, 0);
            head = __atomic_load_n(&g_header->head, __ATOMIC_ACQUIRE);
        }
        __atomic_store_n(&g_header->sleeping, 0u, __ATOMIC_RELAXED);
        while (tail != head) {
            auto* c = reinterpret_cast<const Command*>(ring + (tail & (kRingSize - 1)));
            if (c->size < sizeof(Command) || c->size > kRingSize || (c->size & 7)) die("a broken command");
            run(c);
            tail += c->size;
            __atomic_store_n(&g_header->tail, tail, __ATOMIC_RELEASE);
        }
    }
}

int main(int argc, char** argv) {
    prctl(PR_SET_NAME, "pntgpu");
    g_probe = argc > 1 && !strcmp(argv[1], "--probe");
    const bool info = argc > 1 && !strcmp(argv[1], "--info");
    if (g_probe) {
        init_gl();
        printf("ok: %s\n", glGetString(GL_RENDERER));
        return 0;
    }
    if (info) {
        init_gl();
        DeviceInfo d;
        d.valid = 1;
        snprintf(d.deviceName, sizeof d.deviceName, "%s (OpenGL)", glGetString(GL_RENDERER));
        snprintf(d.driverName, sizeof d.driverName, "OpenGL");
        snprintf(d.driverInfo, sizeof d.driverInfo, "%s", glGetString(GL_VERSION));
        d.apiVersion = 1u << 22 | 1u << 12;
        GLint dim = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &dim);
        d.maxImageDimension2D = u32(dim);
        d.heapCount = 1;
        d.heaps[0].size = d.heaps[0].budget = 512ull << 20;
        d.heaps[0].flags = DeviceInfo::kHeapDeviceLocal;
        return write(1, &d, sizeof d) == sizeof d ? 0 : 1;  // the kernel's socket is standard output here
    }
    signal(SIGPIPE, SIG_IGN);
    void* m = mmap(nullptr, kHeader + kRingSize, PROT_READ | PROT_WRITE, MAP_SHARED, kRingFd, 0);
    if (m == MAP_FAILED) return 1;
    g_header = static_cast<Header*>(m);
    init_gl();
    glGenFramebuffers(1, &g_fbo);
    glGenFramebuffers(1, &g_depth_fbo);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    for (u32 f = 1; f < sizeof g_header->formats; ++f) g_header->formats[f] = Sampled | Filtered | Target | Blendable | Vertex;
    for (u32 f : {20u, 40u, 45u, 55u}) g_header->formats[f] = Depth | Sampled;
    g_header->timestamp_frequency = 1000000000;
    std::thread(socket_thread).detach();
    g_header->ready = 1;
    wake(&g_header->ready);
    ring_loop(static_cast<u8*>(m) + kHeader);
}
