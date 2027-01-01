// Test of driver/gpu_gl: plays the kernel and the display driver against it. Needs no Windows. From the repository's root:
//   g++ -std=c++20 -O2 tests/linux/gpu_gl_test.cpp -o /tmp/gpu_gl_test && /tmp/gpu_gl_test build/linux-x64/pntgpu-gl
#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <csignal>
#include <initializer_list>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../../driver/common/protocol.hpp"
using namespace gpu;

static pid_t child;
static void check(bool ok, const char* what) {
    if (!ok) { printf("FAIL: %s\n", what); if (child > 0) kill(child, SIGKILL); exit(1); }
}
static Header* h;
static u8* ring;
static u32 head;
// A command with something after it.
static void put_data(const void* cmd, size_t n, const void* more, size_t m, Op op) {
    Command c{op, u32((n + m + 7) & ~7ull)};
    memcpy(ring + head, cmd, n);
    memcpy(ring + head + n, more, m);
    memcpy(ring + head, &c, sizeof c);
    head += c.size;
}
template <class T> static void put(T c, Op op) {
    static_assert(sizeof(T) % 8 == 0 || sizeof(T) % 4 == 0);
    c.op = op;
    c.size = (sizeof(T) + 7) & ~7u;
    memcpy(ring + head, &c, sizeof c);
    head += c.size;
}

int main(int argc, char** argv) {
    const char* program = argc > 1 ? argv[1] : "./pntgpu-gl";
    alarm(30);
    int sv[2];
    check(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv), "socketpair");
    int mem = memfd_create("ring", 0);
    check(mem >= 0 && !ftruncate(mem, kHeader + kRingSize), "ring");
    u8* base = (u8*)mmap(nullptr, kHeader + kRingSize, PROT_READ | PROT_WRITE, MAP_SHARED, mem, 0);
    h = (Header*)base;
    ring = base + kHeader;
    child = fork();
    if (!child) {
        int s = fcntl(sv[1], F_DUPFD, 100), m = fcntl(mem, F_DUPFD, 100);
        dup2(s, kSocketFd);
        dup2(m, kRingFd);
        execl(program, "pntgpu", nullptr);
        _exit(127);
    }
    close(sv[1]);
    for (int i = 0; i < 500 && !h->ready; ++i) usleep(10000);
    check(h->ready && !h->lost, "pntgpu not ready");

    ArenaRequest q{Readback, 0, 1 << 20};
    check(send(sv[0], &q, sizeof q, 0) == sizeof q, "send");
    u32 number = 0;
    iovec io{&number, sizeof number};
    alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int))];
    msghdr msg{};
    msg.msg_iov = &io;
    msg.msg_iovlen = 1;
    msg.msg_control = ctl;
    msg.msg_controllen = sizeof ctl;
    check(recvmsg(sv[0], &msg, 0) == sizeof number && number && CMSG_FIRSTHDR(&msg), "arena");
    int afd;
    memcpy(&afd, CMSG_DATA(CMSG_FIRSTHDR(&msg)), sizeof afd);
    u8* arena = (u8*)mmap(nullptr, q.size, PROT_READ | PROT_WRITE, MAP_SHARED, afd, 0);

    ImageCmd im{};
    im.id = 1, im.format = 87, im.dimension = 2, im.width = 64, im.height = 32, im.depth = im.mips = im.layers = im.samples = 1;
    put(im, Op::CreateImage);
    ViewCmd v{};
    v.id = 1, v.resource = 1, v.kind = ViewKind::Target, v.format = 87;
    put(v, Op::CreateView);
    ClearCmd c{};
    c.view = 1;
    c.f[0] = 1, c.f[1] = 0.5f, c.f[2] = 0, c.f[3] = 1;
    put(c, Op::ClearTarget);
    PresentCmd p{};
    p.image = 1, p.to = {number, 256}, p.pitch = 64 * 4, p.width = 64, p.height = 32;
    put(p, Op::Present);
    // A pattern goes up into one image, over to another, and back down; the same bytes then go through two buffers.
    u32* words = reinterpret_cast<u32*>(arena);
    const u32 up = 65536, down = 131072, a = 196608, b = 200704;
    for (u32 i = 0; i < 16 * 16; ++i) words[up / 4 + i] = 0x01020304u * (i + 1);
    im.id = 2, im.width = im.height = 16;
    put(im, Op::CreateImage);
    im.id = 3;
    put(im, Op::CreateImage);
    TransferCmd t{};
    t.image = 2, t.w = t.h = 16, t.d = 1, t.at = {number, up}, t.row_pitch = 64;
    put(t, Op::ImageUpload);
    CopyImageCmd ci{};
    ci.to = 3, ci.from = 2, ci.w = ci.h = 16, ci.d = 1;
    put(ci, Op::CopyImage);
    t.image = 3, t.at = {number, down};
    put(t, Op::ImageReadback);
    BufferCmd bc{};
    bc.id = 1, bc.size_bytes = 1024, bc.at = {number, a};
    put(bc, Op::CreateBuffer);
    bc.id = 2, bc.at = {number, b};
    put(bc, Op::CreateBuffer);
    CopyBufferCmd cb{};
    cb.to = 1, cb.bytes = 1024, cb.place = {number, down};
    put(cb, Op::CopyBuffer);
    cb.to = 2, cb.from = 1, cb.place = {};
    put(cb, Op::CopyBuffer);
    // A triangle over the upper left half: position and colour from vertices, times a colour from a constant buffer.
    u32 vs[] = {0x00010040, 0, 0x0300005F, 0x001010F2, 0, 0x0300005F, 0x001010F2, 1, 0x04000067, 0x001020F2, 0, 1,
                0x03000065, 0x001020F2, 1, 0x05000036, 0x001020F2, 0, 0x00101E46, 0, 0x05000036, 0x001020F2, 1, 0x00101E46, 1,
                0x0100003E};
    u32 ps[] = {0x00000040, 0, 0x04000059, 0x00208E46, 0, 1, 0x03001062, 0x001010F2, 1, 0x03000065, 0x001020F2, 0,
                0x08000038, 0x001020F2, 0, 0x00101E46, 1, 0x00208E46, 0, 0, 0x0100003E};
    vs[1] = sizeof vs / 4;
    ps[1] = sizeof ps / 4;
    ShaderCmd sc{};
    sc.id = 1, sc.words = vs[1];
    put_data(&sc, sizeof sc, vs, sizeof vs, Op::CreateShader);
    sc.id = 2, sc.words = ps[1];
    put_data(&sc, sizeof sc, ps, sizeof ps, Op::CreateShader);
    const LayoutElement le[] = {{0, 0, 2, 0, 0, 0}, {0, 16, 28, 0, 0, 1}};
    LayoutCmd lc{};
    lc.id = 1, lc.count = 2;
    put_data(&lc, sizeof lc, le, sizeof le, Op::CreateLayout);
    const u32 vat = 262144, iat = 266240, cat = 270336;
    struct Vertex { float p[4]; u32 colour; };
    const Vertex tri[] = {{{-1, 1, 0.5f, 1}, ~0u}, {{1, 1, 0.5f, 1}, ~0u}, {{-1, -1, 0.5f, 1}, ~0u}};
    const unsigned short idx[] = {0, 1, 2};
    const float magenta[] = {1, 0, 1, 1};
    memcpy(arena + vat, tri, sizeof tri);
    memcpy(arena + iat, idx, sizeof idx);
    memcpy(arena + cat, magenta, sizeof magenta);
    const struct { u32 id, bytes, at; } bufs[] = {{3, sizeof tri, vat}, {4, sizeof idx, iat}, {5, sizeof magenta, cat}};
    for (auto& x : bufs) {
        BufferCmd k{};
        k.id = x.id, k.size_bytes = x.bytes, k.at = {number, x.at};
        put(k, Op::CreateBuffer);
    }
    ObjectCmd o{};
    o.id = 1, o.value = 1;
    put(o, Op::Shader);
    o.id = 2, o.value = 0;
    put(o, Op::Shader);
    o.id = 1;
    put(o, Op::Layout);
    o.id = 4;
    put(o, Op::Topology);
    VertexBuffersCmd vb{};
    vb.count = 1;
    const VertexBuffer one{3, sizeof(Vertex), 0};
    put_data(&vb, sizeof vb, &one, sizeof one, Op::VertexBuffers);
    IndexBufferCmd ib{};
    ib.buffer = 4, ib.format = 57;
    put(ib, Op::IndexBuffer);
    BindCmd bind{};
    bind.stage = 0, bind.count = 1;
    const u32 constant_id = 5;
    put_data(&bind, sizeof bind, &constant_id, sizeof constant_id, Op::Constants);
    ImageCmd target{};
    target.id = 4, target.format = 87, target.dimension = 2, target.width = target.height = 32;
    target.depth = target.mips = target.layers = target.samples = 1;
    put(target, Op::CreateImage);
    ViewCmd tv{};
    tv.id = 2, tv.resource = 4, tv.kind = ViewKind::Target, tv.format = 87;
    put(tv, Op::CreateView);
    ClearCmd blue{};
    blue.view = 2, blue.f[2] = 1, blue.f[3] = 1;
    put(blue, Op::ClearTarget);
    TargetsCmd targets{};
    targets.target[0] = 2;
    put(targets, Op::Targets);
    ViewportsCmd vps{};
    vps.count = 1, vps.v[0][2] = vps.v[0][3] = 32, vps.v[0][5] = 1;
    put(vps, Op::Viewports);
    DrawCmd d{};
    d.count = 3, d.instances = 1;
    put(d, Op::DrawIndexed);
    PresentCmd shown{};
    shown.image = 4, shown.to = {number, 524288}, shown.pitch = 128, shown.width = shown.height = 32;
    put(shown, Op::Present);
    // The same triangle again with a texture: half transparent green, blended over blue.
    const u32 tex_ps[] = {0x00000040, 0, 0x0300005A, 0x00106000, 0, 0x04001858, 0x00107000, 0, 0x00005555,
                          0x03001062, 0x001010F2, 1, 0x03000065, 0x001020F2, 0,
                          0x09000045, 0x001020F2, 0, 0x00101046, 1, 0x00107E46, 0, 0x00106000, 0, 0x0100003E};
    u32 tp[sizeof tex_ps / 4];
    memcpy(tp, tex_ps, sizeof tp);
    tp[1] = sizeof tp / 4;
    sc.id = 3, sc.words = tp[1];
    put_data(&sc, sizeof sc, tp, sizeof tp, Op::CreateShader);
    const u32 texel = 0x8000FF00;  // BGRA in memory: green with half alpha
    memcpy(arena + 274432, &texel, 4);
    target.id = 5, target.width = target.height = 1;
    put(target, Op::CreateImage);
    TransferCmd up1{};
    up1.image = 5, up1.w = up1.h = up1.d = 1, up1.at = {number, 274432}, up1.row_pitch = 4;
    put(up1, Op::ImageUpload);
    tv.id = 3, tv.resource = 5, tv.kind = ViewKind::Texture;
    put(tv, Op::CreateView);
    SamplerCmd sm{};
    sm.id = 1, sm.address[0] = sm.address[1] = sm.address[2] = 3, sm.max_lod = 1000;
    put(sm, Op::CreateSampler);
    BlendCmd bl{};
    bl.id = 1, bl.target[0] = {1, 5, 6, 1, 2, 1, 1, 15};
    put(bl, Op::CreateBlend);
    BlendStateCmd bs{};
    bs.id = 1;
    put(bs, Op::Blend);
    bind.stage = 0;
    const u32 view_id = 3, sampler_id = 1;
    put_data(&bind, sizeof bind, &view_id, 4, Op::Textures);
    put_data(&bind, sizeof bind, &sampler_id, 4, Op::Samplers);
    o.id = 3, o.value = 0;
    put(o, Op::Shader);
    put(blue, Op::ClearTarget);
    put(d, Op::DrawIndexed);
    shown.to = {number, 532480};
    put(shown, Op::Present);
    // Depth, culling and scissors: the magenta triangle again, over blue, each time with one thing in its way.
    o.id = 2, o.value = 0;
    put(o, Op::Shader);
    BlendStateCmd off{};
    put(off, Op::Blend);
    ImageCmd deep{};
    deep.id = 6, deep.format = 45, deep.dimension = 2, deep.width = deep.height = 32, deep.bind = 0x40;
    deep.depth = deep.mips = deep.layers = deep.samples = 1;
    put(deep, Op::CreateImage);
    ViewCmd dv{};
    dv.id = 4, dv.resource = 6, dv.kind = ViewKind::Depth, dv.format = 45;
    put(dv, Op::CreateView);
    targets.depth = 4;
    put(targets, Op::Targets);
    auto shoot = [&](u32 slot) {
        put(blue, Op::ClearTarget);
        put(d, Op::DrawIndexed);
        shown.to = {number, 540672 + slot * 4096};
        put(shown, Op::Present);
    };
    ClearCmd z{};
    z.view = 4, z.flags = 3, z.f[0] = 0.25f;
    put(z, Op::ClearDepth);
    shoot(0);  // behind what is there: nothing
    z.f[0] = 1;
    put(z, Op::ClearDepth);
    shoot(1);  // in front: drawn
    RasterCmd ra{};
    ra.id = 1, ra.fill = 3, ra.cull = 2, ra.depth_clip = 1;
    put(ra, Op::CreateRaster);
    ObjectCmd use{};
    use.id = 1;
    put(use, Op::Raster);
    put(z, Op::ClearDepth);
    shoot(2);  // its front is culled: nothing
    ra.id = 2, ra.cull = 1, ra.scissor = 1;
    put(ra, Op::CreateRaster);
    use.id = 2;
    put(use, Op::Raster);
    ScissorsCmd sx{};
    sx.count = 1, sx.r[0][0] = sx.r[0][1] = 16, sx.r[0][2] = sx.r[0][3] = 32;
    put(sx, Op::Scissors);
    put(z, Op::ClearDepth);
    shoot(3);  // scissored away from the pixel that is looked at
    FlushCmd f{};
    f.serial = 1;
    put(f, Op::Flush);
    __atomic_store_n(&h->head, head, __ATOMIC_SEQ_CST);
    __atomic_store_n(&h->sleeping, 0u, __ATOMIC_SEQ_CST);
    syscall(SYS_futex, &h->sleeping, FUTEX_WAKE, 1, nullptr, nullptr, 0);
    for (int i = 0; i < 500 && h->completed != 1; ++i) usleep(10000);
    check(h->completed == 1 && !h->lost, "flush not completed");

    const u8* first = arena + 256;
    const u8* last = first + (64 * 32 - 1) * 4;
    for (const u8* x : {first, last})  // BGRA
        check(x[0] == 0 && x[1] >= 127 && x[1] <= 128 && x[2] == 255 && x[3] == 255, "wrong pixels");
    check(arena[255] == 0 && last[4] == 0, "wrote outside the frame");
    check(!memcmp(arena + up, arena + down, 1024), "texture upload, copy or readback");
    check(!memcmp(arena + up, arena + b, 1024), "buffer copy");
    const u8* px = arena + 524288;
    const u8* inside = px + (4 * 32 + 4) * 4;     // upper left: magenta
    const u8* outside = px + (28 * 32 + 28) * 4;  // lower right: still blue
    check(inside[0] == 255 && inside[1] == 0 && inside[2] == 255, "the triangle is missing or has a wrong colour");
    check(outside[0] == 255 && outside[2] == 0, "the triangle covers too much");
    const u8* mixed = arena + 532480 + (4 * 32 + 4) * 4;  // blue, green, red
    check(mixed[0] >= 126 && mixed[0] <= 129 && mixed[1] >= 126 && mixed[1] <= 129 && mixed[2] == 0, "texture or blending");
    auto red = [&](u32 slot) { return arena[540672 + slot * 4096 + (4 * 32 + 4) * 4 + 2]; };
    check(red(0) == 0, "depth test lets through what is behind");
    check(red(1) == 255, "depth test stops what is in front");
    check(red(2) == 0, "front faces are not culled");
    check(red(3) == 0, "scissor");
    puts("OK: arena, textures, buffers, drawing, blending, depth, culling and scissors work");
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
}
