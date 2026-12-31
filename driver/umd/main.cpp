// pntd3d.dll: the user-mode display driver for the phone's GPU. It keeps no pictures itself: it
// turns the runtime's calls into commands for the process that has the Vulkan driver, and hands
// out the memory textures and buffers go through.
#include <math.h>
#include <string.h>

#include "client.hpp"
#include "ddi.hpp"
#include "shared.hpp"

namespace {

constexpr HRESULT kStillDrawing = HRESULT(0x887B0001);  // DXGI_DDI_ERR_WASSTILLDRAWING, not DXGI's own
constexpr HRESULT kDeviceRemoved = HRESULT(0x887A0005);

// NV12, P010 and P016, the pictures of videos: the brightness of each pixel, then the colours of every four. Here they are two
// images, which shaders see as two anyway.
bool planar(u32 f) { return f >= 103 && f <= 105; }
u32 plane_format(u32 f, u32 plane) { return f == 103 ? (plane ? 49 : 61) : plane ? 35 : 56; }  // R8, R8G8, R16, R16G16
bool fits(u32 start, u32 count, u32 limit) { return start <= limit && count <= limit - start; }

struct Resource {
    u32 id;
    bool buffer, staging;
    u8 usage;
    bool gpu_writes;  // the GPU may have written to it since the processor did
    u32 bytes;        // of a buffer, or of a mapped texture in all
    u32 format, dimension, width, height, depth, mips, layers, samples, bind, stride;
    Slice written;    // how many bytes stream output has put in this buffer
    Slice memory;     // a buffer's, a staging or dynamic texture's
    Slice shown;      // of a swap chain's last buffer: the frame that is on the screen, as the present has copied it
    u32 shown_busy;   // the submission that copies it there
    u32 busy;         // the last submission that uses a staging resource
    u32 mapped;       // which part of a dynamic texture
    Surface* surface;
    UINT opened;      // the kernel's handle, of a texture that another device has made
    u32 colors;       // of a planar texture: the image of its second plane
    u8 planes, plane;  // 2 and which one: for what is done to one after the other (plane_of)
    bool tight;       // its rows are without gaps: a frame that the kernel has

    Resource plane_of(u32 n) const {
        Resource p = *this;
        p.format = plane_format(format, n), p.planes = 2, p.plane = u8(n), p.id = n ? colors : id;
        return p;
    }

    bool has_subresource(u32 sub) const { return buffer ? sub == 0 : mips && sub / mips < layers; }
    // A tight slice may fit in 32 bits while the same slice with aligned rows does not.
    struct Layout { u32 w, h, d, row; u64 slice; };
    Layout layout(u32 mip, bool mapped) const {
        auto f = format_info(planar(format) ? plane_format(format, 0) : format);
        Layout p{max_u(1, width >> mip), max_u(1, height >> mip), max_u(1, depth >> mip), 0, 0};
        if (plane) p.w = (p.w + 1) / 2, p.h = (p.h + 1) / 2;
        p.row = (p.w + f.block - 1) / f.block * f.bytes;
        if (mapped && !tight) {
            // Mapped rows start on 64-byte boundaries and contain whole texels.
            const u32 unit = f.bytes == 12 ? 192 : 64;
            p.row = (p.row + unit - 1) / unit * unit;
        }
        p.slice = u64(p.row) * ((p.h + f.block - 1) / f.block);
        return p;
    }
    // Only narrow pitches for the DDI and wire after creation has checked the layout.
    struct Part { u32 offset, w, h, d, row, slice; };
    Part part(u32 mip, bool mapped = false) const {
        const auto p = layout(mip, mapped);
        return {0, p.w, p.h, p.d, p.row, u32(p.slice)};
    }
    // What a level takes in memory.
    u64 level_size(u32 mip) const {
        const auto p = layout(mip, true);
        if (!planes && !planar(format)) return (p.slice * p.d + 63) & ~63ull;
        const u32 rows = max_u(1, height >> mip);
        return (u64(p.row) * (rows + (rows + 1) / 2) + 63) & ~63ull;
    }
    // Subresource s of a texture that lies in memory: all levels of one layer, then the next.
    Part linear(u32 s) const {
        u32 mip = s % mips, layer = s / mips, at = 0, all = 0;
        for (u32 m = 0; m < mips; ++m) {
            if (m == mip) at = all;
            all += u32(level_size(m));  // linear_size was checked before allocation
        }
        Part p = part(mip, true);
        p.offset = at + layer * all + (plane ? max_u(1, height >> mip) * p.row : 0);
        // Mapped RGB32 rows are multiples of 192. The allocation itself is only 256-byte aligned.
        if (!tight && format_info(format).bytes == 12) p.offset += (48 - memory.offset % 48) % 48;
        return p;
    }
    u64 linear_size() const {
        u64 all = 0;
        for (u32 m = 0; m < mips; ++m) all += level_size(m);
        return all * layers;
    }
};
struct ViewObject {
    u32 id;
    ViewKind kind;
    Resource* of;
    Slice counter;
};
struct Numbered {
    u32 id;
};
enum StageNumber { PS, VS, GS, HS, DS, CS };

// The server keeps these values in its Context across submissions and device switches.
// Zero is a real binding (unbind), so a zeroed Device starts with no valid entries.
struct Binding {
    u32 id, value;
    bool valid;

    bool matches(u32 i, u32 v) const { return valid && id == i && value == v; }
    void forget(u32 i) { if (id == i) valid = false; }
};
struct PipelineBindings {
    Binding shader[CS + 1], layout, topology, raster, depth, blend;
    // Cache logical IDs and relative offsets. MoveBuffer updates their backing storage on the server.
    VertexBuffer vertex[32];
    bool vertex_valid[32];
    Binding index;
    u32 index_offset;
    struct Slot { u32 id; bool valid; };
    Slot textures[CS + 1][128], samplers[CS + 1][16];
    float factor[4];
    struct Constant { u32 id, offset, length; bool valid; };
    Constant constants[CS + 1][16];
    float viewport[16][6];
    RECT scissor[16];
    u32 viewport_count, scissor_count;
    bool viewports_known, scissors_known;
    u32 targets[9];  // eight color views followed by the depth view
    bool targets_known;
};

struct Query {
    u32 id, kind;
    u32 serial;
    Slice result;
    bool began, ended;
    HRESULT failure;
};
struct Device {
    Client* client;
    u32 context;
    Handle runtime, core;
    void* const* kernel;     // D3DDDI_DEVICECALLBACKS
    void* const* callbacks;  // D3D11DDI_CORELAYER_DEVICECALLBACKS
    void (WINAPI* process)(Handle);
    bool processing;
    void** dxgi;             // DXGI_DDI_BASE_CALLBACKS
    HANDLE present;          // the kernel's context
    u32 cs_uav[64];
    bool cs_uav_valid;
    bool skip;               // a predicate says not to draw
    Resource* streams[4];
    Resource* vertices;      // in slot 0, for DrawAuto
    UINT vertex_stride, vertex_offset;
    Pace pace;
    u32 pending_polls;
    PipelineBindings bound;

    void error(HRESULT e) { reinterpret_cast<void (WINAPI*)(Handle, HRESULT)>(callbacks[0])(core, e); }

    // The D3D11 runtime defers destruction until the immediate context gives
    // it a chance to drain its queue. Run on the calling thread, outside the
    // client lock: this callback can reenter the driver to destroy resources.
    void retire_objects() {
        if (!process || processing || client->lost()) return;
        processing = true;
        process(core);
        processing = false;
    }
};

Device& dev(Handle h) { return *static_cast<Device*>(h.p); }

template <typename R, typename... A>
void* fn(R (WINAPI* f)(A...)) { return reinterpret_cast<void*>(f); }

// The lock, with this device's commands.
struct Use : Locked {
    Device& d;
    explicit Use(Handle h) : Use(dev(h)) {}
    explicit Use(Device& d) : Locked(*d.client), d(d) {
        if (c.context != d.context && !c.lost()) {
            auto* k = c.command<ContextCmd>(Op::Context);
            k->id = d.context;
            k->end = 0;
            c.push();
            c.context = d.context;
        }
    }
    template <typename T>
    T& add(Op op) { return *c.command<T>(op); }
    void object(Op op, u32 id, u32 value = 0) {
        auto& k = add<ObjectCmd>(op);
        k.id = id, k.value = value;
        c.push();
    }
    bool binding_lost() const {
        if (!c.lost()) return false;
        d.error(kDeviceRemoved);
        return true;
    }
    void bind(Binding& last, Op op, u32 id, u32 value = 0) {
        if (binding_lost() || last.matches(id, value)) return;
        object(op, id, value);
        if (!binding_lost()) last = {id, value, true};  // reserving ring space can lose the reader
    }
    HRESULT allocation_error() const { return c.reader_alive() ? E_OUTOFMEMORY : kDeviceRemoved; }
    HRESULT poll(u32 serial, bool may_flush) {
        if (c.lost()) return kDeviceRemoved;
        if (serial == c.serial() && may_flush) c.flush();
        if (serial != c.serial() && c.done(serial)) return c.lost() ? kDeviceRemoved : S_OK;
        if (!(++d.pending_polls & 63) && !c.poll_submission(serial)) return kDeviceRemoved;
        return c.lost() ? kDeviceRemoved : kStillDrawing;
    }
};

// ---- buffers and textures ----

struct MipInfo { UINT w, h, d, pw, ph, pd; };
struct Data { const void* memory; UINT row, slice; };
struct CreateResourceArgs {  // D3D11DDIARG_CREATERESOURCE
    const MipInfo* mips;
    const Data* data;
    UINT dimension, usage, bind, map, misc, format, samples, quality, levels, layers;
    void* primary;
    UINT stride;
};
enum { kBuffer = 1, kTexture1D, kTexture2D, kTexture3D, kCube, kBufferEx };
enum { kDynamic = 2, kStaging = 3 };

struct Box { INT left, top, front, right, bottom, back; };

bool empty(const Box& b) { return b.right <= b.left || b.bottom <= b.top || b.back <= b.front; }

// The DDI can name the padded last block of a BC mip. The wire extent is in logical texels.
bool texture_box(const Resource& r, u32 sub, const Box* box, Box& b) {
    if (!r.has_subresource(sub)) return false;
    auto p = r.part(sub % r.mips);
    b = box ? *box : Box{0, 0, 0, INT(p.w), INT(p.h), INT(p.d)};
    const u32 block = format_info(r.format).block;
    auto axis = [block](INT start, INT& end, u32 limit) {
        if (u32(start) >= limit || u32(start) % block) return false;
        if (u32(end) == (limit + block - 1) / block * block) end = INT(limit);
        return u32(end) == limit || (u32(end) < limit && !(u32(end) % block));
    };
    return axis(b.left, b.right, p.w) && axis(b.top, b.bottom, p.h) && b.front >= 0 && u32(b.back) <= p.d;
}

bool valid_pitch(u32 bytes, u32 rows, u32 slices, u32 row, u32 slice) {
    const u64 span = u64(rows - 1) * row + bytes;
    return (rows == 1 || row >= bytes) && (slices == 1 || slice >= span) && u64(slices - 1) * slice + span <= SIZE_MAX;
}

void transfer(Use& u, Op op, const Resource& image, u32 sub, u32 x, u32 y, u32 z, u32 w, u32 h, u32 d, Place at, u32 row, u32 slice) {
    auto& k = u.add<TransferCmd>(op);
    k.image = image.id;
    k.mip = sub % image.mips;
    k.layer = sub / image.mips;
    k.x = x, k.y = y, k.z = z, k.w = w, k.h = h, k.d = d;
    k.at = at;
    k.row_pitch = row, k.slice_pitch = slice, k.pad = 0;
    u.c.push();
}

// Memory for texels: Vulkan wants the offset to be a multiple of their size.
Slice take_texels(Client& c, u64 size, u32 bytes, u32& skip) {
    if (bytes == 12) size += 12;
    if (size > UINT32_MAX) return {};
    Slice s = c.take_texels(u32(size));
    skip = bytes == 12 ? (12 - s.offset % 12) % 12 : 0;
    return s;
}

HRESULT upload(Use& u, const Resource& r, u32 sub, const Box* box, const void* data, u32 row, u32 slice) {
    if (box && empty(*box)) return S_OK;
    Box b;
    if (!data || !texture_box(r, sub, box, b) || r.samples > 1) return E_INVALIDARG;
    if (planar(r.format)) {
        const Box half{b.left / 2, b.top / 2, b.front, (b.right + 1) / 2, (b.bottom + 1) / 2, b.back};
        if (!valid_pitch(u32(half.right - half.left) * format_info(plane_format(r.format, 1)).bytes,
                         u32(b.bottom - b.top + half.bottom - half.top), 1, row, slice)) return E_INVALIDARG;
        if (HRESULT e = upload(u, r.plane_of(0), sub, &b, data, row, slice); e < 0) return e;
        return upload(u, r.plane_of(1), sub, &half, static_cast<const u8*>(data) + u64(row) * u32(b.bottom - b.top), row, slice);
    }
    auto f = format_info(r.format);
    u32 w = u32(b.right - b.left), h = u32(b.bottom - b.top), d = u32(b.back - b.front);
    u32 bytes = (w + f.block - 1) / f.block * f.bytes, rows = (h + f.block - 1) / f.block, skip;
    if (!valid_pitch(bytes, rows, d, row, slice)) return E_INVALIDARG;
    if (r.staging) {
        if (!u.c.wait(r.busy)) return kDeviceRemoved;
        auto p = r.linear(sub);
        const u32 at = p.offset + u32(b.front) * p.slice + u32(b.top) / f.block * p.row + u32(b.left) / f.block * f.bytes;
        copy_rows(u.c.at(r.memory) + at, p.row, p.slice, static_cast<const u8*>(data), row, slice, bytes, rows, d);
        return S_OK;
    }
    const u64 total = u64(bytes) * rows * d;
    Slice s = take_texels(u.c, total, f.bytes, skip);
    if (!s) return u.allocation_error();
    copy_rows(u.c.at(s) + skip, bytes, bytes * rows, static_cast<const u8*>(data), row, slice, bytes, rows, d);
    transfer(u, Op::ImageUpload, r, sub, u32(b.left), u32(b.top), u32(b.front), w, h, d, s.place(skip), bytes, bytes * rows);
    u.c.give_texels(s);
    if (total >= 65536) u.c.wake();
    return u.c.lost() ? kDeviceRemoved : S_OK;
}

void move_buffer(Use& u, Resource& r) {
    auto& k = u.add<BufferCmd>(Op::MoveBuffer);
    k.id = r.id, k.size_bytes = r.bytes, k.at = r.memory.place(), k.bind = r.bind, k.stride = r.stride;
    u.c.push();
}

// Memory the kernel can show, and the kernel's object for it.
HRESULT make_surface(Device& d, Resource& r, HANDLE runtime) {
    auto* s = new Surface;
    u32 share = 0;
    auto part = r.part(0);
    s->pitch = part.row;
    const u32 bytes = planar(r.format) ? part.slice + r.plane_of(1).part(0).slice : part.slice;
    HRESULT e = S_OK;
    const void* memory = nullptr;
    {
        Use u(d);
        s->memory = u.c.take(bytes, Readback);
        if (!s->memory) e = u.allocation_error();
        else {
            memory = u.c.at(s->memory);  // another device can grow the arena table during the callback
            if (runtime) g_shares.sweep(u), share = g_shares.add(r.id, r.colors);
        }
    }
    if (s->memory) {
        // First as the kernel's Object::what, then what another device needs that opens it.
        SharedTexture what{{0, r.width, r.height, 1, r.format, s->pitch, bytes, 1},
                           GetCurrentProcessId(), r.id, r.colors, share, r.dimension, r.depth, r.mips, r.layers, r.samples, r.bind};
        AllocationInfo info{0, memory, &what, sizeof what, 0, 0};
        AllocateArgs al{nullptr, 0, runtime, 0, 1, &info};
        e = reinterpret_cast<HRESULT (WINAPI*)(HANDLE, AllocateArgs*)>(d.kernel[0])(d.runtime.p, &al);
        s->allocation = info.handle;
        if (e < 0) Use(d).c.give(s->memory);
        else if (runtime) {
            Locked l(*d.client);
            g_shares.find(r.id)->allocation = info.handle;
        }
    }
    if (e < 0) {
        say("[pntd3d] no allocation to present: %08x", unsigned(e));
        delete s;
        return e;
    }
    r.surface = s;
    return S_OK;
}

SIZE_T WINAPI size_resource(Handle, const CreateResourceArgs*) { return sizeof(Resource); }
HRESULT create_resource_in(Use& u, const CreateResourceArgs* a, Handle to) {
    auto& r = *static_cast<Resource*>(to.p);
    memset(&r, 0, sizeof r);
    if (u.c.lost()) return kDeviceRemoved;
    r.buffer = a->dimension == kBuffer || a->dimension == kBufferEx;
    r.staging = a->usage == kStaging;
    r.usage = u8(a->usage);
    r.format = a->format;
    r.width = a->mips[0].w;
    r.height = r.buffer ? 1 : max_u(1, a->mips[0].h);
    r.depth = r.buffer ? 1 : max_u(1, a->mips[0].d);
    r.mips = max_u(1, a->levels);
    r.layers = max_u(1, a->layers);
    r.samples = max_u(1, a->samples);
    r.bind = (a->bind & 0x7F) | (a->bind & 0x100 ? 0x80 : 0);  // here 0x80 is PRESENT and 0x100 unordered access
    r.stride = a->stride;
    r.dimension = a->dimension;
    if (!r.width) return E_INVALIDARG;
    // A 4:2:0 picture has one UV texel per 2x2 pixels. Each array layer holds a single level.
    const bool two = planar(r.format);
    if (two && (r.dimension != kTexture2D || r.depth != 1 || r.mips != 1 || r.samples != 1 || r.width % 2 || r.height % 2)) return E_INVALIDARG;
    if (r.buffer) {
        r.bytes = r.width;
        if (a->data && !a->data->memory) return E_INVALIDARG;
        // take already rounds up to at least 256-byte granularity.
        r.memory = u.c.take(r.bytes, r.staging ? Readback : Upload);
        if (!r.memory) return u.allocation_error();
        r.id = u.c.new_id(Buffers);
        if (a->data) memcpy(u.c.at(r.memory), a->data[0].memory, r.bytes);
        else memset(u.c.at(r.memory), 0, r.bytes);
        auto& k = u.add<BufferCmd>(Op::CreateBuffer);
        k.id = r.id, k.size_bytes = r.bytes, k.at = r.memory.place(), k.bind = r.bind, k.stride = r.stride;
        u.c.push();
        return S_OK;
    }
    if (r.dimension == kCube) r.layers = max_u(r.layers, 6);
    // Keep mip shifts, row pitches and subresource indices within the D3D11 limits.
    const auto f = format_info(r.format);
    if (!f.bytes || r.width > 16384 || r.height > 16384 || r.depth > 2048 || r.layers > 2048 ||
        r.mips > 32u - u32(__builtin_clz(max_u(r.width, max_u(r.height, r.depth))))) return E_INVALIDARG;
    if (r.layout(0, false).slice > UINT32_MAX) return E_OUTOFMEMORY;
    if (r.staging || r.usage == kDynamic) {
        const u64 bytes = r.linear_size();
        if (bytes > UINT32_MAX - 32) return E_OUTOFMEMORY;
        r.bytes = u32(bytes);
    }
    if (r.staging) {
        r.memory = u.c.take(r.bytes + 32, Readback);  // room to align RGB32 to both 12 and 16
        if (!r.memory) return u.allocation_error();
        if (a->data)
            for (u32 s = 0; s < r.mips * r.layers; ++s)
                if (HRESULT e = upload(u, r, s, nullptr, a->data[s].memory, a->data[s].row, a->data[s].slice); e < 0) {
                    u.c.give(r.memory);
                    r.memory = {};
                    return e;
                }
        return S_OK;
    }
    r.id = u.c.new_id(Images);
    if (two) r.colors = u.c.new_id(Images);
    for (u32 n = 0; n < (two ? 2 : 1); ++n) {
        auto& k = u.add<ImageCmd>(Op::CreateImage);
        k.id = n ? r.colors : r.id, k.format = two ? plane_format(r.format, n) : r.format;
        k.dimension = r.dimension == kTexture1D ? 1 : r.dimension == kTexture3D ? 3 : 2;
        k.width = n ? (r.width + 1) / 2 : r.width, k.height = n ? (r.height + 1) / 2 : r.height;
        k.depth = r.depth, k.mips = r.mips, k.layers = r.layers, k.samples = r.samples;
        k.bind = r.bind | (a->misc & 1 ? 0x28 : 0);
        k.misc = r.dimension == kCube ? 4 : 0;
        u.c.push();
    }
    if (a->data && r.samples == 1)
        for (u32 s = 0; s < r.mips * r.layers; ++s)
            if (HRESULT e = upload(u, r, s, nullptr, a->data[s].memory, a->data[s].row, a->data[s].slice); e < 0) {
                if (!u.c.lost()) {
                    u.object(Op::DestroyImage, r.id);
                    if (r.colors) u.object(Op::DestroyImage, r.colors);
                }
                u.c.free_id(Images, r.id);
                if (r.colors) u.c.free_id(Images, r.colors);
                r.id = r.colors = 0;
                return e;
            }
    return S_OK;
}
void WINAPI destroy_resource(Handle h, Handle o);
void WINAPI create_resource(Handle h, const CreateResourceArgs* a, Handle to, Handle runtime) {
    HRESULT e;
    {
        Use u(h);
        e = create_resource_in(u, a, to);
    }
    auto& r = *static_cast<Resource*>(to.p);
    // What is shared (2, or one of the later kinds) or shown has to be known to the kernel.
    if (e >= 0 && (a->misc & 2) && !r.buffer && r.id) {
        e = make_surface(dev(h), r, runtime.p);
        if (e < 0) destroy_resource(h, to);  // undo both planes and the share before reporting failure
    }
    if (e < 0) dev(h).error(e);
}

struct OpenResourceArgs {  // D3D10DDIARG_OPENRESOURCE
    UINT count;
    const OpenedAllocation* infos;
    UINT kernel;
    const void* data;
    UINT size;
};
SIZE_T WINAPI size_opened(Handle, const OpenResourceArgs*) { return sizeof(Resource); }
void WINAPI open_resource(Handle h, const OpenResourceArgs* a, Handle to, Handle runtime) {
    Use u(h);
    auto& r = *static_cast<Resource*>(to.p);
    memset(&r, 0, sizeof r);
    auto* t = a->count == 1 && a->infos[0].size >= sizeof(SharedTexture) ? a->infos[0].data : nullptr;
    if (!t || t->process != GetCurrentProcessId() || !g_shares.open(t->image, t->colors, t->serial)) {
        say("[pntd3d] a shared texture cannot be opened");
        return u.d.error(E_INVALIDARG);
    }
    r.id = t->image;
    r.colors = t->colors;
    r.width = t->what[1], r.height = t->what[2], r.format = t->what[4];
    r.dimension = t->dimension, r.depth = t->depth, r.mips = t->mips, r.layers = t->layers, r.samples = t->samples, r.bind = t->bind;
    r.gpu_writes = true;
    r.opened = a->infos[0].handle;
}
void WINAPI destroy_resource(Handle h, Handle o) {
    auto& r = *static_cast<Resource*>(o.p);
    UINT allocations[2], count = 0;
    bool shared = false;
    {
        Use u(h);
        for (auto& s : u.d.streams)
            if (s == &r) s = nullptr;
        if (u.d.vertices == &r) u.d.vertices = nullptr;
        if (r.buffer && r.id) {
            auto& b = u.d.bound;
            b.index.forget(r.id);
            for (auto& stage : b.constants)
                for (auto& slot : stage)
                    if (slot.id == r.id) slot.valid = false;
            for (u32 i = 0; i < 32; ++i)
                if (b.vertex[i].buffer == r.id) b.vertex_valid[i] = false;
        }
        u.c.give(r.written);
        if (auto* o = r.id && !r.buffer ? g_shares.find(r.id) : nullptr) {
            shared = true;
            --o->users;
        } else if (r.id) {
            u.object(r.buffer ? Op::DestroyBuffer : Op::DestroyImage, r.id);
            u.c.free_id(r.buffer ? Buffers : Images, r.id);
            if (r.colors) u.object(Op::DestroyImage, r.colors), u.c.free_id(Images, r.colors);
        }
        u.c.give(r.memory);
        if (r.surface) {
            Surface& s = *r.surface;
            if (s.release(u.c)) u.c.give(s.memory);
            if (s.allocation) allocations[count++] = s.allocation;
            delete r.surface;
            r.surface = nullptr;
        }
        // Present on an opened texture creates a separate readback allocation.
        if (r.opened) allocations[count++] = r.opened;
        r.id = r.colors = r.opened = 0;
    }
    if (count) {
        struct { HANDLE resource; UINT count; const UINT* list; } a{nullptr, count, allocations};
        reinterpret_cast<HRESULT (WINAPI*)(HANDLE, const void*)>(dev(h).kernel[1])(dev(h).runtime.p, &a);
    }
    if (shared) {
        Use u(h);
        g_shares.sweep(u);
    }
}

struct Mapped { void* data; UINT row, slice; };

void WINAPI map(Handle h, Handle o, UINT sub, UINT type, UINT flags, Mapped* m) {
    Use u(h);
    auto& r = *static_cast<Resource*>(o.p);
    *m = {};
    if (u.c.lost()) return u.d.error(kDeviceRemoved);
    if (!r.has_subresource(sub)) return u.d.error(E_INVALIDARG);
    if (r.staging) {
        if (flags & 0x100000) {  // DONOTWAIT
            if (HRESULT e = u.poll(r.busy, true); e < 0) return u.d.error(e);
        } else if (!u.c.wait(r.busy)) return u.d.error(kDeviceRemoved);
    } else if (type != 5) {  // WRITE_DISCARD: another piece of memory
        if (!r.buffer && r.usage != kDynamic) return u.d.error(E_INVALIDARG);
        Slice s = u.c.take(r.buffer ? r.bytes : r.bytes + 32, Upload);
        if (!s) return u.d.error(u.allocation_error());
        u.c.give(r.memory);
        r.memory = s;
        if (r.buffer) move_buffer(u, r);
    }
    if (!r.memory) return u.d.error(E_INVALIDARG);
    u8* p = u.c.at(r.memory);
    if (r.buffer) {
        *m = {p, r.bytes, r.bytes};
        return;
    }
    auto q = r.linear(sub);
    r.mapped = sub;
    *m = {p + q.offset, q.row, planar(r.format) ? q.slice + (q.h + 1) / 2 * q.row : q.slice};
}
void WINAPI unmap(Handle h, Handle o, UINT sub) {
    auto& r = *static_cast<Resource*>(o.p);
    if (r.buffer || r.staging) return;
    Use u(h);  // a dynamic texture
    if (!r.memory || sub != r.mapped || !r.has_subresource(sub)) return u.d.error(E_INVALIDARG);
    if (planar(r.format)) {
        for (u32 n = 0; n < 2; ++n) {
            Resource one = r.plane_of(n);
            auto p = one.linear(sub);
            transfer(u, Op::ImageUpload, one, sub, 0, 0, 0, p.w, p.h, p.d, r.memory.place(p.offset), p.row, p.slice);
        }
        return;
    }
    auto p = r.linear(sub);
    transfer(u, Op::ImageUpload, r, sub, 0, 0, 0, p.w, p.h, p.d, r.memory.place(p.offset), p.row, p.slice);
}
BOOL WINAPI staging_busy(Handle h, Handle o) {
    Use u(h);
    auto& r = *static_cast<Resource*>(o.p);
    return u.poll(r.busy, false) == kStillDrawing;
}

void copy_buffer(Use& u, Resource& to, u32 at, const Resource* from, u32 from_at, Place place, u32 bytes) {
    auto& k = u.add<CopyBufferCmd>(Op::CopyBuffer);
    k.to = to.id, k.to_offset = at, k.from = from ? from->id : 0, k.from_offset = from_at, k.bytes = bytes, k.place = place;
    u.c.push();
    to.gpu_writes = true;
    to.busy = u.c.serial();
    if (from) const_cast<Resource*>(from)->busy = u.c.serial();
}

void WINAPI update(Handle h, Handle o, UINT sub, const Box* box, const void* data, UINT row, UINT slice) {
    Use u(h);
    auto& r = *static_cast<Resource*>(o.p);
    if (u.c.lost()) return u.d.error(kDeviceRemoved);
    if (!r.buffer) {
        if (HRESULT e = upload(u, r, sub, box, data, row, slice); e < 0) u.d.error(e);
        return;
    }
    if (box && box->right <= box->left) return;
    u32 at = box ? u32(box->left) : 0, end = box ? u32(box->right) : r.bytes;
    if (!data || sub || at >= end || end > r.bytes) return u.d.error(E_INVALIDARG);
    bool all = at == 0 && end == r.bytes, shared = r.bind & 0x90;  // the GPU writes there: views may have its address
    if (!shared && (all || (!r.gpu_writes && r.bytes <= 65536))) {
        // Drawing goes on undisturbed when the buffer moves to memory with the new contents.
        Slice s = u.c.take(r.bytes, r.staging ? Readback : Upload);
        if (!s) return u.d.error(u.allocation_error());
        u8* p = u.c.at(s);
        // Upload memory is write-combined. Don't read back the bytes we replace.
        if (at) memcpy(p, u.c.at(r.memory), at);
        memcpy(p + at, data, end - at);
        if (end < r.bytes) memcpy(p + end, u.c.at(r.memory) + end, r.bytes - end);
        u.c.give(r.memory);
        r.memory = s;
        r.gpu_writes = false;
        r.busy = 0;  // earlier copies still refer to the retired slice
        move_buffer(u, r);
        return;
    }
    Slice s = u.c.take(end - at, Upload);
    if (!s) return u.d.error(u.allocation_error());
    memcpy(u.c.at(s), data, end - at);
    copy_buffer(u, r, at, nullptr, 0, s.place(), end - at);
    u.c.give(s);
}

void copy_part(Use& u, Resource& to, u32 to_sub, u32 x, u32 y, u32 z, Resource& from, u32 from_sub, const Box* box) {
    if (u.c.lost()) return u.d.error(kDeviceRemoved);
    if (to.buffer != from.buffer || !to.has_subresource(to_sub) || !from.has_subresource(from_sub)) return u.d.error(E_INVALIDARG);
    if (to.buffer) {
        if (box && box->right <= box->left) return;
        u32 a = box ? u32(box->left) : 0, b = box ? u32(box->right) : from.bytes;
        if (a >= b || b > from.bytes || !fits(x, b - a, to.bytes)) return u.d.error(E_INVALIDARG);
        copy_buffer(u, to, x, &from, a, {}, b - a);
        return;
    }
    if (box && empty(*box)) return;
    if (from.shown) {
        if (from_sub) return u.d.error(E_INVALIDARG);  // the surface holds just one frame
        Resource frame = from;
        frame.staging = true, frame.tight = true, frame.memory = from.shown, frame.shown = {}, frame.busy = from.shown_busy;
        return copy_part(u, to, to_sub, x, y, z, frame, from_sub, box);
    }
    Box b;
    if (!texture_box(from, from_sub, box, b) || planar(from.format) != planar(to.format) || from.samples != to.samples) return u.d.error(E_INVALIDARG);
    u32 w = u32(b.right - b.left), h = u32(b.bottom - b.top), d = u32(b.back - b.front);
    auto target = to.part(to_sub % to.mips);
    const auto src_format = format_info(from.format), dst_format = format_info(to.format);
    const u32 block = dst_format.block;
    if (src_format.bytes != dst_format.bytes || x % block || y % block || !fits(z, d, target.d)) return u.d.error(E_INVALIDARG);
    if (!from.staging && (src_format.block > 1 || block > 1)) {
        // On BC formats NoBuffers means the server decoded the blocks. Staging
        // still holds original blocks that can be uploaded but not read back.
        const auto& formats = u.c.header().formats;
        const bool src_decoded = src_format.block > 1 && (formats[from.format] & NoBuffers);
        const bool dst_decoded = !to.staging && block > 1 && (formats[to.format] & NoBuffers);
        // DXGI groups each BC family's typeless and two typed formats in consecutive triples.
        if (src_decoded != dst_decoded || (src_decoded && (from.format - 70) / 3 != (to.format - 70) / 3)) return u.d.error(E_INVALIDARG);
    }
    // VkImageCopy uses source texels. Each whole BC block maps to one equally sized
    // uncompressed color texel. Check the destination and size uploads in its own units.
    u32 dst_w = w, dst_h = h;
    if (src_format.block != block) {
        const u32 plain = block == 1 ? to.format : from.format;
        if ((plain >= 19 && plain <= 22) || w % src_format.block || h % src_format.block) return u.d.error(E_INVALIDARG);
        dst_w = w / src_format.block * block;
        dst_h = h / src_format.block * block;
    }
    if (!fits(x, dst_w, target.w) || !fits(y, dst_h, target.h) ||
        (dst_w % block && x + dst_w != target.w) || (dst_h % block && y + dst_h != target.h)) return u.d.error(E_INVALIDARG);
    if (planar(from.format)) {
        for (u32 n = 0; n < 2; ++n) {
            Resource t = to.plane_of(n), f = from.plane_of(n);
            const Box part = n ? Box{b.left / 2, b.top / 2, 0, (b.right + 1) / 2, (b.bottom + 1) / 2, 1} : b;
            copy_part(u, t, to_sub, n ? x / 2 : x, n ? y / 2 : y, z, f, from_sub, &part);
            to.busy = t.busy, from.busy = f.busy;
        }
        return;
    }
    auto offset = [](const Resource& r, u32 sub, u32 x, u32 y, u32 z, Resource::Part& q) {
        auto f = format_info(r.format);
        q = r.linear(sub);
        return q.offset + z * q.slice + y / f.block * q.row + x / f.block * f.bytes;
    };
    Resource::Part q;
    if (to.staging && from.staging) {
        if (!u.c.wait(from.busy) || !u.c.wait(to.busy)) return u.d.error(kDeviceRemoved);
        auto f = format_info(from.format);
        Resource::Part r;
        u32 at = offset(from, from_sub, u32(b.left), u32(b.top), u32(b.front), q), dst = offset(to, to_sub, x, y, z, r);
        copy_rows(u.c.at(to.memory) + dst, r.row, r.slice, u.c.at(from.memory) + at, q.row, q.slice, (w + f.block - 1) / f.block * f.bytes, (h + f.block - 1) / f.block, d);
    } else if (to.staging) {
        u32 at = offset(to, to_sub, x, y, z, q);
        transfer(u, Op::ImageReadback, from, from_sub, u32(b.left), u32(b.top), u32(b.front), w, h, d, to.memory.place(at), q.row, q.slice);
        to.busy = u.c.serial();
    } else if (from.staging) {
        u32 at = offset(from, from_sub, u32(b.left), u32(b.top), u32(b.front), q);
        transfer(u, Op::ImageUpload, to, to_sub, x, y, z, dst_w, dst_h, d, from.memory.place(at), q.row, q.slice);
        from.busy = u.c.serial();
    } else {
        auto& k = u.add<CopyImageCmd>(Op::CopyImage);
        k.to = to.id, k.to_mip = to_sub % to.mips, k.to_layer = to_sub / to.mips, k.x = x, k.y = y, k.z = z;
        k.from = from.id, k.from_mip = from_sub % from.mips, k.from_layer = from_sub / from.mips;
        k.fx = u32(b.left), k.fy = u32(b.top), k.fz = u32(b.front), k.w = w, k.h = h, k.d = d, k.format = 0;
        u.c.push();
    }
}
void WINAPI copy_region(Handle h, Handle to, UINT to_sub, UINT x, UINT y, UINT z, Handle from, UINT from_sub, const Box* box) {
    Use u(h);
    copy_part(u, *static_cast<Resource*>(to.p), to_sub, x, y, z, *static_cast<Resource*>(from.p), from_sub, box);
}
// Direct3D 11.1 has flags after the parameters of some functions.
void WINAPI update1(Handle h, Handle o, UINT sub, const Box* box, const void* data, UINT row, UINT slice, UINT) { update(h, o, sub, box, data, row, slice); }
void WINAPI copy_region1(Handle h, Handle to, UINT to_sub, UINT x, UINT y, UINT z, Handle from, UINT from_sub, const Box* box, UINT) {
    copy_region(h, to, to_sub, x, y, z, from, from_sub, box);
}
void WINAPI copy(Handle h, Handle to, Handle from) {
    Use u(h);
    auto &t = *static_cast<Resource*>(to.p), &f = *static_cast<Resource*>(from.p);
    for (u32 s = 0, n = t.buffer ? 1 : t.mips * t.layers; s < n; ++s) copy_part(u, t, s, 0, 0, 0, f, s, nullptr);
}
HRESULT resolve_image(Use& u, const Resource& t, UINT to_sub, const Resource& f, UINT from_sub, UINT format) {
    if (u.c.lost()) return kDeviceRemoved;
    if (t.buffer || f.buffer || t.staging || f.staging || !t.has_subresource(to_sub) || !f.has_subresource(from_sub) ||
        f.samples <= 1 || t.samples != 1) return E_INVALIDARG;
    auto dst = t.part(to_sub % t.mips), src = f.part(from_sub % f.mips);
    if (dst.w != src.w || dst.h != src.h) return E_INVALIDARG;
    auto& k = u.add<CopyImageCmd>(Op::Resolve);
    memset(static_cast<void*>(&k.to), 0, sizeof k - sizeof(Command));
    k.to = t.id, k.to_mip = to_sub % t.mips, k.to_layer = to_sub / t.mips;
    k.from = f.id, k.from_mip = from_sub % f.mips, k.from_layer = from_sub / f.mips, k.format = format;
    u.c.push();
    return u.c.lost() ? kDeviceRemoved : S_OK;
}
void WINAPI resolve(Handle h, Handle to, UINT to_sub, Handle from, UINT from_sub, UINT format) {
    Use u(h);
    HRESULT e = resolve_image(u, *static_cast<Resource*>(to.p), to_sub, *static_cast<Resource*>(from.p), from_sub, format);
    if (e < 0) u.d.error(e);
}

// ---- views ----

struct ViewArgs {  // D3D11DDIARG_CREATESHADERRESOURCEVIEW and the others
    Handle resource;
    UINT format, dimension;
    UINT v[4];
};

void WINAPI create_view(Use& u, ViewKind kind, const ViewArgs* a, const UINT* v, void* to) {
    auto& o = *static_cast<ViewObject*>(to);
    memset(static_cast<void*>(&o), 0, sizeof o);
    auto& r = *static_cast<Resource*>(a->resource.p);
    if (u.c.lost()) return u.d.error(kDeviceRemoved);
    if (r.staging || r.buffer != (a->dimension == kBuffer || a->dimension == kBufferEx)) return u.d.error(E_INVALIDARG);
    o.kind = kind, o.of = &r;
    ViewCmd k{};
    k.resource = r.id, k.kind = kind, k.format = a->format, k.mips = 1;
    if (kind == ViewKind::Depth) k.flags = a->v[0] & 3;
    if (r.colors && format_info(a->format).bytes > format_info(plane_format(r.format, 0)).bytes) k.resource = r.colors;
    enum { DBuffer = 1, D1, D2, D2MS, D3, DCube, D1A, D2A, D2MSA, DCubeA };
    bool ms = r.samples > 1;
    switch (a->dimension) {
    case kBuffer:
    case kBufferEx:
        k.dimension = DBuffer, k.first = v[0], k.count = v[1];
        if (a->dimension == kBufferEx || kind == ViewKind::Uav) k.flags = v[2];
        break;
    case kTexture3D:
        if (kind == ViewKind::Texture) k.dimension = D3, k.mip = v[0], k.mips = v[1], k.count = 1;
        else k.dimension = kind == ViewKind::Uav ? D3 : D2A, k.mip = v[0], k.first = v[1], k.count = v[2];
        break;
    case kCube:
        if (kind == ViewKind::Texture) {
            k.mip = v[0], k.mips = v[1], k.first = v[2];
            if (k.first >= r.layers) return u.d.error(E_INVALIDARG);
            k.count = min_u(max_u(1, v[3]), (r.layers - k.first) / 6) * 6;
            k.dimension = k.count > 6 ? DCubeA : DCube;
            break;
        }
        [[fallthrough]];
    default: {
        bool one = a->dimension == kTexture1D;
        k.mip = v[0], k.first = v[1];
        if (kind == ViewKind::Texture) k.mips = v[2], k.count = v[3];
        else k.count = v[2];
        bool array = k.count > 1;
        k.dimension = one ? (array ? D1A : D1) : ms ? (array ? D2MSA : D2MS) : array ? D2A : D2;
    }
    }
    if (r.buffer) {
        // FirstElement and NumElements are in DWORDs for raw views, strides for structured
        // views and texels for typed views. Never expose the rest of the shared arena.
        const u32 unit = (k.flags & 1) ? 4 : k.format ? format_info(k.format).bytes : r.stride;
        if (!unit || !k.count || !fits(k.first, k.count, r.bytes / unit)) return u.d.error(E_INVALIDARG);
    } else {
        // The reader treats zero lengths as one. Check the base before subtracting or shifting.
        if (k.mip >= r.mips || !k.mips) return u.d.error(E_INVALIDARG);
        k.mips = min_u(k.mips, r.mips - k.mip);
        u32 all = r.dimension == kTexture3D ? max_u(1, r.depth >> k.mip) : r.layers;
        if (k.first >= all || !k.count) return u.d.error(E_INVALIDARG);
        k.count = min_u(k.count, all - k.first);
    }
    if (kind == ViewKind::Uav && r.buffer && (k.flags & 6)) {  // a hidden counter
        o.counter = u.c.take(256, Upload);
        if (!o.counter) return u.d.error(u.allocation_error());
        *reinterpret_cast<u32*>(u.c.at(o.counter)) = 0, k.counter = o.counter.place();
    }
    k.id = o.id = u.c.new_id(Views);
    auto& c = u.add<ViewCmd>(Op::CreateView);
    k.op = c.op, k.size = c.size;
    c = k;
    u.c.push();
}
SIZE_T WINAPI size_view(Handle, const void*) { return sizeof(ViewObject); }
template <ViewKind K>
void WINAPI create_view(Handle h, const ViewArgs* a, Handle to, Handle) {
    Use u(h);
    create_view(u, K, a, a->v + (K == ViewKind::Depth ? 1 : 0), to.p);  // a depth view has flags first
}
// ComputeUavs replaces the whole table. Counter resets belong only to the current call.
void send_uavs(Use& u, UINT start, UINT n, const UINT* counts) {
    auto& k = u.add<UavsCmd>(Op::ComputeUavs);
    k.start = 0, k.count = 64;
    memcpy(k.uav, u.d.cs_uav, sizeof k.uav);
    memset(k.counts, 0xFF, sizeof k.counts);
    if (counts) memcpy(k.counts + start, counts, n * sizeof(UINT));
    u.c.push();
    u.d.cs_uav_valid = !u.binding_lost();
}
void WINAPI destroy_view(Handle h, Handle o) {
    Use u(h);
    auto& v = *static_cast<ViewObject*>(o.p);
    if (!v.id) return;
    auto& b = u.d.bound;
    if (v.kind == ViewKind::Texture) {
        for (auto& stage : b.textures)
            for (auto& slot : stage)
                if (slot.id == v.id) slot.valid = false;
    } else if (v.kind == ViewKind::Uav) {
        bool changed = false;
        for (auto& id : u.d.cs_uav)
            if (id == v.id) id = 0, changed = true;
        if (changed) send_uavs(u, 0, 0, nullptr);
    } else {
        for (u32 id : b.targets)
            if (id == v.id) b.targets_known = false;
    }
    u.object(Op::DestroyView, v.id);
    u.c.free_id(Views, v.id);
    u.c.give(v.counter);
    v.id = 0;
}

// ---- state objects ----

SIZE_T WINAPI size_small(Handle, const void*) { return sizeof(Numbered); }
template <Table T, Op O>
void WINAPI destroy_small(Handle h, Handle o) {
    Use u(h);
    u32 id = static_cast<Numbered*>(o.p)->id;
    u.object(O, id);
    // The next object in this table can get the very same number and handle storage.
    auto& b = u.d.bound;
    if constexpr (T == Shaders) {
        for (auto& stage : b.shader) stage.forget(id);
    } else if constexpr (T == Samplers) {
        for (auto& stage : b.samplers)
            for (auto& slot : stage)
                if (slot.id == id) slot.valid = false;
    } else if constexpr (T == Blends) b.blend.forget(id);
    else if constexpr (T == Depths) b.depth.forget(id);
    else if constexpr (T == Rasters) b.raster.forget(id);
    else if constexpr (T == Layouts) b.layout.forget(id);
    if (T != Layouts) u.c.free_id(T, id);
}
u32 id_of(Handle h) { return h.p ? static_cast<Numbered*>(h.p)->id : 0; }
static_assert(offsetof(ViewObject, id) == 0 && offsetof(Resource, id) == 0);

struct ElementArgs { UINT slot, offset, format, per_instance, step, reg; };
struct LayoutArgs { const ElementArgs* elements; UINT count; };
void WINAPI create_layout(Handle h, const LayoutArgs* a, Handle to, Handle) {
    Use u(h);
    u32 id = static_cast<Numbered*>(to.p)->id = u.c.new_id(Layouts);
    auto* k = u.c.command<LayoutCmd>(Op::CreateLayout, u64(a->count) * sizeof(LayoutElement));
    if (!k) return u.d.error(E_OUTOFMEMORY);
    k->id = id, k->count = a->count;
    static_assert(sizeof(ElementArgs) == sizeof(LayoutElement));
    memcpy(static_cast<void*>(k + 1), a->elements, a->count * sizeof(LayoutElement));
    u.c.push();
}
struct TargetBlendArgs1 { BOOL enable, logic; UINT src, dst, op, src_alpha, dst_alpha, op_alpha, logic_op; u8 mask; };  // Direct3D 11.1
struct TargetBlendArgs { BOOL enable; UINT src, dst, op, src_alpha, dst_alpha, op_alpha; u8 mask; };
template <typename T>
struct BlendArgs { BOOL coverage, independent; T target[8]; };
template <typename T>
void WINAPI create_blend(Handle h, const BlendArgs<T>* a, Handle to, Handle) {
    Use u(h);
    u32 id = static_cast<Numbered*>(to.p)->id = u.c.new_id(Blends);
    auto& k = u.add<BlendCmd>(Op::CreateBlend);
    k.id = id, k.coverage = a->coverage, k.logic = 0;
    if constexpr (std::is_same_v<T, TargetBlendArgs1>) k.logic = a->target[0].logic ? a->target[0].logic_op + 1 : 0;  // one for all targets
    for (int i = 0; i < 8; ++i) {
        auto& t = a->target[a->independent ? i : 0];
        k.target[i] = {u32(t.enable), t.src, t.dst, t.op, t.src_alpha, t.dst_alpha, t.op_alpha, t.mask};
    }
    u.c.push();
}
struct DepthArgs { BOOL enable; UINT write, func; BOOL stencil, front_on, back_on; u8 read_mask, write_mask; StencilFace front, back; };
void WINAPI create_depth(Handle h, const DepthArgs* a, Handle to, Handle) {
    Use u(h);
    u32 id = static_cast<Numbered*>(to.p)->id = u.c.new_id(Depths);
    auto& k = u.add<DepthCmd>(Op::CreateDepth);
    k.id = id, k.enable = a->enable, k.write = a->write, k.func = a->func, k.stencil = a->stencil, k.read_mask = a->read_mask, k.write_mask = a->write_mask;
    k.front = a->front, k.back = a->back;
    u.c.push();
}
struct RasterArgs { UINT fill, cull; BOOL ccw; INT bias; float clamp, slope; BOOL clip, scissor, multisample, line_aa; };
struct RasterArgs1 : RasterArgs { UINT forced; };  // Direct3D 11.1
template <typename T>
void WINAPI create_raster(Handle h, const T* a, Handle to, Handle) {
    Use u(h);
    u32 id = static_cast<Numbered*>(to.p)->id = u.c.new_id(Rasters);
    auto& k = u.add<RasterCmd>(Op::CreateRaster);
    k.id = id, k.forced = 0;
    static_assert(sizeof(RasterArgs1) == 11 * sizeof(UINT));  // and RasterCmd goes on like it
    memcpy(&k.fill, a, sizeof *a);
    u.c.push();
}
struct SamplerArgs { UINT filter, address[3]; float bias; UINT anisotropy, func; float border[4], min, max; };
void WINAPI create_sampler(Handle h, const SamplerArgs* a, Handle to, Handle) {
    Use u(h);
    u32 id = static_cast<Numbered*>(to.p)->id = u.c.new_id(Samplers);
    auto& k = u.add<SamplerCmd>(Op::CreateSampler);
    k.id = id;
    memcpy(&k.filter, a, sizeof *a);
    u.c.push();
}

void send_shader(Use& u, u32 id, const UINT* code, const StreamEntry* so, u32 n, const UINT* strides, u32 stride_count, u32 raster) {
    auto* k = u.c.command<ShaderCmd>(Op::CreateShader, u64(code[1]) * 4 + u64(n) * sizeof(StreamEntry));
    if (!k) return u.d.error(E_OUTOFMEMORY);
    k->id = id, k->words = code[1], k->so_count = n, k->raster_stream = raster;
    for (u32 i = 0; i < 4; ++i) k->so_stride[i] = i < stride_count ? strides[i] : 0;
    memcpy(static_cast<void*>(k + 1), code, code[1] * 4);
    if (n) memcpy(reinterpret_cast<UINT*>(k + 1) + code[1], so, n * sizeof(StreamEntry));
    u.c.push();
    u.c.wake();
}
SIZE_T WINAPI size_shader(Handle, const UINT*, const void*) { return sizeof(Numbered); }
void WINAPI create_shader(Handle h, const UINT* code, Handle to, Handle, const void*) {
    Use u(h);
    u32 id = static_cast<Numbered*>(to.p)->id = u.c.new_id(Shaders);
    send_shader(u, id, code, nullptr, 0, nullptr, 0, 0);
}
void WINAPI create_compute_shader(Handle h, const UINT* code, Handle to, Handle) { create_shader(h, code, to, {}, nullptr); }
struct StreamArgs { UINT stream, slot, reg; u8 mask; };
struct GeometryArgs { const UINT* code; const StreamArgs* entries; UINT count; const UINT* strides; UINT stride_count, raster; };
SIZE_T WINAPI size_geometry(Handle, const GeometryArgs*, const void*) { return sizeof(Numbered); }
void WINAPI create_geometry(Handle h, const GeometryArgs* a, Handle to, Handle, const void*) {
    Use u(h);
    u32 id = static_cast<Numbered*>(to.p)->id = u.c.new_id(Shaders);
    std::vector<StreamEntry> e;
    u32 at[4] = {};
    for (u32 i = 0; i < a->count; ++i) {
        auto& s = a->entries[i];
        u32 n = u32(__builtin_popcount(s.mask)), slot = s.slot & 3;
        if (s.reg != ~0u && n) e.push_back({u8(s.stream), u8(s.reg), u8(__builtin_ctz(s.mask)), u8(n), u8(slot), {}, at[slot]});
        at[slot] += n * 4;
    }
    UINT strides[4];
    for (u32 i = 0; i < 4; ++i) strides[i] = i < a->stride_count && a->strides && a->strides[i] ? a->strides[i] : at[i];
    static const UINT nothing[] = {0x00010040, 3, 0x0100003E};  // vs_4_0, ret: only the declaration matters
    send_shader(u, id, a->code ? a->code : nothing, e.data(), u32(e.size()), strides, 4, a->raster);
}

// ---- the pipeline's state ----

template <StageNumber S>
void WINAPI set_shader(Handle h, Handle o) {
    Use u(h);
    u.bind(u.d.bound.shader[S], Op::Shader, id_of(o), S);
}
template <StageNumber S>
void WINAPI set_shader_ifaces(Handle h, Handle o, UINT, const UINT*, const void*) { set_shader<S>(h, o); }

// Keep one contiguous packet, from the first changed slot through the last.
template <typename Matches>
UINT trim_slots(UINT& n, Matches matches) {
    UINT first = 0;
    while (first < n && matches(first)) ++first;
    while (n > first + 1 && matches(n - 1)) --n;
    n -= first;
    return first;
}

template <Op O, StageNumber S>
void WINAPI set_slots(Handle h, UINT start, UINT n, const Handle* o) {
    if (!n) return;
    Use u(h);
    if (u.binding_lost()) return;
    if (!o || !fits(start, n, O == Op::Textures ? 128 : 16)) return u.d.error(E_INVALIDARG);
    static_assert(O == Op::Textures || O == Op::Samplers);
    auto* slots = O == Op::Textures ? u.d.bound.textures[S] : u.d.bound.samplers[S];
    const UINT first = trim_slots(n, [&](UINT i) {
        const auto& slot = slots[start + i];
        return slot.valid && slot.id == id_of(o[i]);
    });
    if (!n) return;
    start += first;
    o += first;
    auto* k = u.c.command<BindCmd>(O, u64(n) * 4);
    if (!k) return u.d.error(E_OUTOFMEMORY);
    k->stage = S, k->start = start, k->count = n, k->parts = 0;
    auto* p = reinterpret_cast<u32*>(k + 1);
    for (UINT i = 0; i < n; ++i) p[i] = id_of(o[i]);
    u.c.push();
    if (u.binding_lost()) return;
    for (UINT i = 0; i < n; ++i) slots[start + i] = {id_of(o[i]), true};
}

// The DDI specifies 16-byte constants. A shader can see at most 4096 starting at first[i].
template <StageNumber S>
void set_constants_range(Handle h, UINT start, UINT n, const Handle* o, const UINT* first, const UINT* count) {
    if (!n) return;
    Use u(h);
    if (u.binding_lost()) return;
    if (!o || !fits(start, n, 16)) return u.d.error(E_INVALIDARG);
    const bool ranged = first || count;
    auto* slots = u.d.bound.constants[S] + start;
    u32 ids[16], offsets[16], lengths[16];
    for (UINT i = 0; i < n; ++i) {
        auto* r = static_cast<Resource*>(o[i].p);
        const u64 at = r && first ? u64(first[i]) * 16 : 0;
        if (!r || !r->id || (ranged && (at >= r->bytes || (count && !count[i])))) {
            ids[i] = offsets[i] = lengths[i] = 0;
            continue;
        }
        const u32 constants = count ? min_u(count[i], 4096) : 4096;
        ids[i] = r->id;
        offsets[i] = u32(at);
        lengths[i] = ranged ? min_u(r->bytes - u32(at), constants * 16) : 65536;
    }
    // A length-only change affects what the shader can read. Both DDI versions
    // share this cache, including the implicit 64 KiB window of a plain binding.
    const UINT lo = trim_slots(n, [&](UINT i) {
        const auto& slot = slots[i];
        return slot.valid && slot.id == ids[i] && slot.offset == offsets[i] && slot.length == lengths[i];
    });
    if (!n) return;
    auto* k = u.c.command<BindCmd>(Op::Constants, n * (ranged ? 3 : 1) * sizeof(u32));
    if (!k) return u.d.error(E_OUTOFMEMORY);
    k->stage = S, k->start = start + lo, k->count = n, k->parts = ranged ? 2 : 0;
    auto* p = reinterpret_cast<u32*>(k + 1);
    memcpy(p, ids + lo, n * sizeof(u32));
    if (ranged) {
        memcpy(p + n, offsets + lo, n * sizeof(u32));
        memcpy(p + 2 * n, lengths + lo, n * sizeof(u32));
    }
    u.c.push();
    if (u.binding_lost()) return;
    for (UINT i = lo; i < lo + n; ++i) slots[i] = {ids[i], offsets[i], lengths[i], true};
}
template <StageNumber S>
void WINAPI set_constants0(Handle h, UINT start, UINT n, const Handle* o) {
    set_constants_range<S>(h, start, n, o, nullptr, nullptr);
}
template <StageNumber S>
void WINAPI set_constants(Handle h, UINT start, UINT n, const Handle* o, const UINT* first, const UINT* count) {
    set_constants_range<S>(h, start, n, o, first, count);
}

void WINAPI set_layout(Handle h, Handle o) {
    Use u(h);
    u.bind(u.d.bound.layout, Op::Layout, id_of(o));
}
void WINAPI set_topology(Handle h, UINT t) {
    Use u(h);
    u.bind(u.d.bound.topology, Op::Topology, t);
}
void WINAPI set_raster(Handle h, Handle o) {
    Use u(h);
    u.bind(u.d.bound.raster, Op::Raster, id_of(o));
}
void WINAPI set_depth(Handle h, Handle o, UINT ref) {
    Use u(h);
    u.bind(u.d.bound.depth, Op::DepthState, id_of(o), ref);
}
void WINAPI set_blend(Handle h, Handle o, const float* f, UINT mask) {
    Use u(h);
    if (u.binding_lost()) return;
    static constexpr float ones[4] = {1, 1, 1, 1};
    if (!f) f = ones;
    auto& b = u.d.bound;
    u32 id = id_of(o);
    if (b.blend.matches(id, mask) && !memcmp(b.factor, f, sizeof b.factor)) return;
    auto& k = u.add<BlendStateCmd>(Op::Blend);
    k.id = id, k.mask = mask;
    memcpy(k.factor, f, sizeof k.factor);
    u.c.push();
    if (u.binding_lost()) return;
    b.blend = {id, mask, true};
    memcpy(b.factor, f, sizeof b.factor);
}
void WINAPI set_vertex_buffers(Handle h, UINT start, UINT n, const Handle* o, const UINT* strides, const UINT* offsets) {
    if (!n) return;
    Use u(h);
    if (u.binding_lost()) return;
    if (!o || !strides || !offsets || !fits(start, n, 32)) return u.d.error(E_INVALIDARG);
    auto& b = u.d.bound;
    const UINT first = trim_slots(n, [&](UINT i) {
        const auto& v = b.vertex[start + i];
        return b.vertex_valid[start + i] && v.buffer == id_of(o[i]) && v.stride == strides[i] && v.offset == offsets[i];
    });
    if (n) {
        auto* k = u.c.command<VertexBuffersCmd>(Op::VertexBuffers, u64(n) * sizeof(VertexBuffer));
        if (!k) return u.d.error(E_OUTOFMEMORY);
        k->start = start + first, k->count = n;
        auto* p = reinterpret_cast<VertexBuffer*>(k + 1);
        auto value = [&](UINT i) { return VertexBuffer{id_of(o[i]), strides[i], offsets[i]}; };
        for (UINT i = 0; i < n; ++i) p[i] = value(first + i);
        u.c.push();
        if (u.binding_lost()) return;
        for (UINT i = first; i < first + n; ++i) {
            b.vertex[start + i] = value(i);
            b.vertex_valid[start + i] = true;
        }
    }
    // DrawAuto needs slot zero from the original range, even when it was trimmed.
    if (!start) u.d.vertices = static_cast<Resource*>(o[0].p), u.d.vertex_stride = strides[0], u.d.vertex_offset = offsets[0];
}
void WINAPI set_index_buffer(Handle h, Handle o, UINT format, UINT offset) {
    Use u(h);
    if (u.binding_lost()) return;
    auto& b = u.d.bound;
    const u32 id = id_of(o);
    if (b.index.matches(id, format) && b.index_offset == offset) return;
    auto& k = u.add<IndexBufferCmd>(Op::IndexBuffer);
    k.buffer = id, k.format = format, k.offset = offset, k.pad = 0;
    u.c.push();
    if (u.binding_lost()) return;
    b.index = {id, format, true};
    b.index_offset = offset;
}
void WINAPI set_viewports(Handle h, UINT n, UINT, const float (*v)[6]) {
    Use u(h);
    if (u.binding_lost()) return;
    if (n > 16 || (n && !v)) return u.d.error(E_INVALIDARG);
    auto& b = u.d.bound;
    const size_t bytes = n * sizeof b.viewport[0];
    if (b.viewports_known && b.viewport_count == n && (!n || !memcmp(b.viewport, v, bytes))) return;
    auto& k = u.add<ViewportsCmd>(Op::Viewports);
    k.count = n, k.pad = 0;
    if (n) memcpy(k.v, v, bytes);
    u.c.push();
    if (u.binding_lost()) return;
    if (n) memcpy(b.viewport, v, bytes);
    b.viewport_count = n, b.viewports_known = true;
}
void WINAPI set_scissors(Handle h, UINT n, UINT, const RECT* r) {
    Use u(h);
    if (u.binding_lost()) return;
    if (n > 16 || (n && !r)) return u.d.error(E_INVALIDARG);
    auto& b = u.d.bound;
    const size_t bytes = n * sizeof b.scissor[0];
    if (b.scissors_known && b.scissor_count == n && (!n || !memcmp(b.scissor, r, bytes))) return;
    auto& k = u.add<ScissorsCmd>(Op::Scissors);
    k.count = n, k.pad = 0;
    if (n) memcpy(k.r, r, bytes);
    u.c.push();
    if (u.binding_lost()) return;
    if (n) memcpy(b.scissor, r, bytes);
    b.scissor_count = n, b.scissors_known = true;
}
void WINAPI set_targets(Handle h, const Handle* t, UINT n, UINT, Handle depth, const Handle* uav, const UINT* counts, UINT uav_start, UINT uav_count, UINT, UINT) {
    Use u(h);
    if (u.binding_lost()) return;
    if (n > 8 || (n && !t) || (uav_count && (!uav || !fits(uav_start, uav_count, 64)))) return u.d.error(E_INVALIDARG);
    auto& b = u.d.bound;
    u32 targets[9]{};
    for (UINT i = 0; i < n; ++i) targets[i] = id_of(t[i]);
    targets[8] = id_of(depth);
    // Repeated UAV counter resets and dropping the last UAV are significant.
    if (!uav_count && b.targets_known && !memcmp(targets, b.targets, sizeof targets)) return;
    u.c.pass_boundary();
    if (u.binding_lost()) return;
    auto& k = u.add<TargetsCmd>(Op::Targets);
    memset(k.target, 0, sizeof k - sizeof(Command));
    memcpy(k.target, targets, 8 * sizeof(u32));
    k.depth = targets[8];
    k.uav_start = uav_start, k.uav_count = uav_count;
    for (UINT i = 0; i < k.uav_count; ++i) {
        k.uav[i] = id_of(uav[i]);
        k.counts[i] = counts ? counts[i] : ~0u;
        if (uav[i].p) static_cast<ViewObject*>(uav[i].p)->of->gpu_writes = true;
    }
    u.c.push();
    if (u.binding_lost()) return;
    memcpy(b.targets, targets, sizeof targets);
    b.targets_known = !uav_count;
}
void WINAPI set_uavs(Handle h, UINT start, UINT n, const Handle* uav, const UINT* counts) {
    if (!n) return;
    Use u(h);
    if (u.binding_lost()) return;
    if (!uav || !fits(start, n, 64)) return u.d.error(E_INVALIDARG);
    bool changed = !u.d.cs_uav_valid;
    for (UINT i = 0; i < n; ++i) {
        u32& slot = u.d.cs_uav[start + i];
        const u32 id = id_of(uav[i]);
        if (slot != id || (counts && counts[i] != ~0u)) changed = true;
        slot = id;
        if (uav[i].p) static_cast<ViewObject*>(uav[i].p)->of->gpu_writes = true;
    }
    if (changed) send_uavs(u, start, n, counts);
}
void WINAPI set_streams(Handle h, UINT n, UINT, const Handle* o, const UINT* offsets) {
    Use u(h);
    for (UINT i = 0; i < n && i < 4; ++i) {  // how far stream output has come in each buffer
        auto* r = static_cast<Resource*>(o[i].p);
        if (!r || r->written) continue;
        r->written = u.c.take(256, Upload);  // may submit what there is, so not in the middle of a command
        if (!r->written) return u.d.error(u.allocation_error());
        memset(u.c.at(r->written), 0, 4);
    }
    auto& k = u.add<StreamTargetsCmd>(Op::StreamTargets);
    for (UINT i = 0; i < 4; ++i) {
        auto* r = i < n ? static_cast<Resource*>(o[i].p) : nullptr;
        k.buffer[i] = r ? r->id : 0;
        k.offset[i] = r && offsets ? offsets[i] : ~0u;
        if (r) r->gpu_writes = true;
        u.d.streams[i] = r;
        k.counter[i] = r ? r->written.place() : Place{};
    }
    u.c.push();
}

// ---- drawing ----

void draw_command(Handle h, Op op, u32 count, u32 instances, u32 start, int base, u32 first) {
    Use u(h);
    if (u.d.skip) return;
    auto& k = u.add<DrawCmd>(op);
    k.count = count, k.instances = instances, k.start = start, k.base = base, k.first_instance = first;
    u.c.push();
    u.c.drew();
}
void WINAPI draw(Handle h, UINT n, UINT start) { draw_command(h, Op::Draw, n, 1, start, 0, 0); }
void WINAPI draw_indexed(Handle h, UINT n, UINT start, INT base) { draw_command(h, Op::DrawIndexed, n, 1, start, base, 0); }
void WINAPI draw_instanced(Handle h, UINT n, UINT instances, UINT start, UINT first) { draw_command(h, Op::Draw, n, instances, start, 0, first); }
void WINAPI draw_indexed_instanced(Handle h, UINT n, UINT instances, UINT start, INT base, UINT first) { draw_command(h, Op::DrawIndexed, n, instances, start, base, first); }
void indirect(Handle h, Op op, Handle b, UINT offset, bool indexed) {
    Use u(h);
    if (u.d.skip) return;
    const auto* args = static_cast<Resource*>(b.p);
    const u32 bytes = op == Op::DispatchIndirect ? 12 : indexed ? 20 : 16;
    if (!args || !args->buffer || (offset & 3) || !fits(offset, bytes, args->bytes)) return u.d.error(E_INVALIDARG);
    auto& k = u.add<IndirectCmd>(op);
    k.buffer = args->id, k.offset = offset, k.indexed = indexed;
    u.c.push();
    if (op == Op::DrawIndirect) u.c.drew();
    else u.c.dispatched();
}
void WINAPI draw_indexed_indirect(Handle h, Handle b, UINT offset) { indirect(h, Op::DrawIndirect, b, offset, true); }
void WINAPI draw_indirect(Handle h, Handle b, UINT offset) { indirect(h, Op::DrawIndirect, b, offset, false); }
void WINAPI dispatch(Handle h, UINT x, UINT y, UINT z) {
    Use u(h);
    if (u.d.skip) return;
    auto& k = u.add<DispatchCmd>(Op::Dispatch);
    k.x = x, k.y = y, k.z = z;
    u.c.push();
    u.c.dispatched();
}
void WINAPI dispatch_indirect(Handle h, Handle b, UINT offset) { indirect(h, Op::DispatchIndirect, b, offset, false); }
void WINAPI draw_auto(Handle h) {  // as many vertices as stream output has written
    Use u(h);
    if (u.d.skip || !u.d.vertices || !u.d.vertices->written) return;
    auto& k = u.add<CopyCountCmd>(Op::DrawAuto);
    k.counter = u.d.vertices->written.place(), k.offset = u.d.vertex_stride, k.to = u.d.vertex_offset;
    u.c.push();
    u.c.drew();
}

void WINAPI clear_target(Handle h, Handle v, const float* f) {
    Use u(h);
    auto& k = u.add<ClearCmd>(Op::ClearTarget);
    k.view = id_of(v), k.flags = 0;
    memcpy(k.f, f, 16);
    u.c.push();
}
void WINAPI clear_depth(Handle h, Handle v, UINT flags, float depth, u8 stencil) {
    Use u(h);
    auto& k = u.add<ClearCmd>(Op::ClearDepth);
    k.view = id_of(v), k.flags = flags & 3;
    k.f[0] = depth;
    k.u[1] = stencil;
    u.c.push();
}
template <int Numbers>
void WINAPI clear_uav(Handle h, Handle v, const UINT* x) {
    Use u(h);
    auto& k = u.add<ClearCmd>(Op::ClearUav);
    k.view = id_of(v), k.flags = Numbers;
    memcpy(k.u, x, 16);
    u.c.push();
}
enum { HtTarget = 2, HtUav = 12 };  // D3D11DDI_HANDLETYPE
// The whole of a view, or some rectangles.
void WINAPI clear_view(Handle h, UINT type, Handle v, const float* f, const RECT* r, UINT n) {
    if (r && !n) return;
    if (type == HtTarget && !r) return clear_target(h, v, f);
    if (type == HtUav && !r) return clear_uav<0>(h, v, reinterpret_cast<const UINT*>(f));
    if (type != HtTarget) return say("[pntd3d] rectangles of a view of kind %u are not cleared", type);
    Use u(h);
    static_assert(sizeof(RECT) == 16);
    while (n) {
        const UINT count = min_u(n, (kRingSize - sizeof(ClearRectsCmd)) / sizeof(RECT));
        auto* k = u.c.command<ClearRectsCmd>(Op::ClearRects, count * sizeof *r);
        k->all.view = id_of(v), k->all.flags = 0, k->count = count;
        memcpy(k->all.f, f, 16);
        memcpy(static_cast<void*>(k + 1), r, count * sizeof *r);
        u.c.push();
        r += count;
        n -= count;
    }
}
void WINAPI generate_mips(Handle h, Handle v) { Use(h).object(Op::GenerateMips, id_of(v)); }
void WINAPI copy_count(Handle h, Handle to, UINT offset, Handle view) {
    Use u(h);
    auto& v = *static_cast<ViewObject*>(view.p);
    auto& r = *static_cast<Resource*>(to.p);
    if (!v.counter || !r.buffer || (offset & 3) || !fits(offset, 4, r.bytes)) return u.d.error(E_INVALIDARG);
    auto& k = u.add<CopyCountCmd>(Op::CopyCount);
    k.to = r.id, k.offset = offset, k.counter = v.counter.place();
    u.c.push();
    r.gpu_writes = true;
    r.busy = u.c.serial();
}
void WINAPI flush(Handle h) {
    Use(h).c.flush();
    dev(h).retire_objects();
}
BOOL WINAPI flush1(Handle h, UINT) {
    flush(h);
    return TRUE;
}

BOOL WINAPI flush2(Handle h, UINT, UINT) {
    flush(h);
    return TRUE;
}

// ---- queries ----

enum { QEvent, QOcclusion, QTimestamp, QDisjoint, QStatistics, QOcclusionAny, QStreamStatistics, QStreamOverflow, QStatistics11 };
struct QueryArgs { UINT kind, misc; };
SIZE_T WINAPI size_query(Handle, const void*) { return sizeof(Query); }
void WINAPI create_query(Handle h, const QueryArgs* a, Handle to, Handle) {
    Use u(h);
    auto& q = *static_cast<Query*>(to.p);
    memset(static_cast<void*>(&q), 0, sizeof q);
    q.kind = a->kind;
    q.id = u.c.new_id(Queries);
}
bool counts_stream(const Query& q) { return q.kind == QStreamStatistics || q.kind == QStreamOverflow || q.kind == 9 || q.kind == 13; }  // of stream 0
bool measured(const Query& q) { return counts_stream(q) || q.kind == QOcclusion || q.kind == QOcclusionAny || q.kind == QTimestamp; }
QueryType type_of(const Query& q) { return counts_stream(q) ? QueryType::StreamOut : q.kind == QTimestamp ? QueryType::Timestamp : q.kind == QOcclusionAny ? QueryType::OcclusionAny : QueryType::Occlusion; }
void query_command(Use& u, Op op, const Query& q) {
    auto& k = u.add<QueryCmd>(op);
    k.id = q.id, k.type = u32(type_of(q)), k.result = q.result.place();
    u.c.push();
}
void WINAPI destroy_query(Handle h, Handle o) {
    Use u(h);
    auto& q = *static_cast<Query*>(o.p);
    if (measured(q)) u.object(Op::DestroyQuery, q.id);
    u.c.give(q.result);
    u.c.free_id(Queries, q.id);
}
void WINAPI begin_query(Handle h, Handle o) {
    Use u(h);
    auto& q = *static_cast<Query*>(o.p);
    if (u.c.lost()) return u.d.error(kDeviceRemoved);
    q.began = true;
    q.ended = false;
    q.failure = S_OK;
    if (measured(q)) query_command(u, Op::BeginQuery, q);
}
void WINAPI end_query(Handle h, Handle o) {
    Use u(h);
    auto& q = *static_cast<Query*>(o.p);
    if (u.c.lost()) return u.d.error(kDeviceRemoved);
    if (measured(q)) {
        // Only EndQuery writes the result. Keep its slot across frames once the write is complete.
        if (!q.result || q.serial == u.c.serial() || !u.c.done(q.serial)) {
            u.c.give(q.result);
            q.result = u.c.take(256, Upload);
            if (!q.result) {
                q.failure = u.allocation_error();
                // Cancel the active measurement without returning this query's ID.
                if (q.began && q.failure != kDeviceRemoved) u.object(Op::DestroyQuery, q.id);
                q.began = q.ended = false;
                return u.d.error(q.failure);
            }
        }
        // The reader may have advanced completed while exiting. Recheck before reuse.
        if (u.c.lost()) return u.d.error(kDeviceRemoved);
        query_command(u, Op::EndQuery, q);
        if (u.c.lost()) return u.d.error(kDeviceRemoved);
    }
    q.serial = u.c.serial();
    q.began = false;
    q.ended = true;
    q.failure = S_OK;
}
HRESULT query_result(Use& u, Query& q, void* data, UINT size, bool may_flush, bool wait) {
    if (u.c.lost()) return kDeviceRemoved;
    if (q.failure < 0) return q.failure;
    if (q.began) return u.poll(u.c.serial(), false);
    // Even with a fixed frequency, a disjoint result fences the timestamps in its interval.
    if (q.ended) {
        if (wait) {
            if (!u.c.wait(q.serial)) return kDeviceRemoved;
        } else if (HRESULT e = u.poll(q.serial, may_flush); e < 0) return e;
    }
    if (u.c.lost()) return kDeviceRemoved;
    if (!data || !size) return S_OK;  // status poll only
    u64 v[11] = {};
    if (measured(q) && q.result)
        for (int i = 0; i < 2; ++i) v[i] = reinterpret_cast<QueryResult*>(u.c.at(q.result))->value[i];  // written and needed, of a stream
    u32 n = 8;
    switch (q.kind) {
    case QEvent: v[0] = 1, n = 4; break;
    case QOcclusionAny: n = 4; break;
    case QDisjoint: v[0] = u.c.header().timestamp_frequency, n = 16; break;
    case QStatistics: n = 64; break;
    case QStatistics11: n = 88; break;
    case QStreamOverflow: case 13: v[0] = v[1] > v[0], n = 4; break;
    case 14: case 15: case 16: n = 4; break;
    case QStreamStatistics: case 9: case 10: case 11: case 12: n = 16; break;
    }
    memcpy(data, v, min_u(n, size));
    return S_OK;
}
void WINAPI query_data(Handle h, Handle o, void* data, UINT size, UINT flags) {
    HRESULT result;
    {
        Use u(h);
        result = query_result(u, *static_cast<Query*>(o.p), data, size, !(flags & 1), false);
    }
    if (result < 0) dev(h).error(result);
}
void WINAPI set_predicate(Handle h, Handle o, BOOL value) {
    Use u(h);
    u.d.skip = false;
    if (!o.p) return;
    u64 v[2] = {};
    if (HRESULT e = query_result(u, *static_cast<Query*>(o.p), v, sizeof v, true, true); e < 0) return u.d.error(e);
    u.d.skip = (u32(v[0]) != 0) == (value != 0);
}

// ---- what there is ----

void WINAPI format_support(Handle h, UINT f, UINT* caps) {
    const auto& formats = dev(h).client->header().formats;
    if (planar(f)) {
        // SHADER_SAMPLE requires filtering on both views. The parent has no typed buffer view.
        const u32 both = formats[plane_format(f, 0)] & formats[plane_format(f, 1)];
        constexpr u32 required = Sampled | Filtered;
        *caps = (both & required) == required ? 1u : 0x80000000u;
        return;
    }
    u32 x = f < sizeof formats ? formats[f] : 0, r = 0;
    u32 ms = dev(h).client->header().max_samples;
    if (x & Sampled) r |= 1 | (x & Filtered ? 0x4000 : 0);
    if (x & (Target | Depth)) r |= (x & Target ? 2 : 0) | (ms ? 8 | 0x10 : 0);
    if (f == 21 || f == 22 || f == 46 || f == 47) r &= ~8u;  // half of a depth buffer: only to read
    if (x & Blendable) r |= 4;
    if (x & Vertex) r |= 0x100;
    if (x & Storage) r |= 0x200;
    if ((x & (Vertex | Sampled)) && !(x & NoBuffers)) r |= 0x400;
    *caps = r ? r : 0x80000000;
}
void WINAPI sample_quality(Handle h, UINT f, UINT count, UINT* levels) {
    UINT caps;
    format_support(h, f, &caps);
    bool ok = count == 1 || (count <= 8 && (dev(h).client->header().max_samples & count) && !(count & (count - 1)) && (caps & 8) && !(caps >> 31));
    *levels = ok;

}
void WINAPI sample_quality2(Handle h, UINT f, UINT count, UINT flags, UINT* levels) {
    if (flags) *levels = 0;  // of tiled resources, which there are none of
    else sample_quality(h, f, count, levels);
}
// Where a texture's pieces lie in memory: for resources that say so, which there are none of.
void WINAPI no_layout(Handle, Handle, UINT, UINT* allocation, UINT* layout, UINT* transition, void*) { *allocation = *layout = *transition = 0; }
HRESULT WINAPI no_comment(Handle, Handle, WCHAR*, SIZE_T*) { return E_NOTIMPL; }
void WINAPI counter_info(Handle, UINT* info) { info[0] = info[1] = 0, *reinterpret_cast<u8*>(info + 2) = 0; }
void WINAPI check_counter(Handle h, UINT, void*, UINT*, char*, UINT*, char*, UINT*, char*, UINT*) { dev(h).error(HRESULT(0x887B0002)); }
void WINAPI deferred_sizes(Handle, UINT* n, void*) { *n = 0; }
void WINAPI relocate(Handle, void*) {}
void WINAPI destroy_device(Handle h) {
    Device& d = dev(h);
    {
        Use u(d);
        auto& k = u.add<ContextCmd>(Op::Context);
        k.id = d.context, k.end = 1;
        u.c.push();
        u.c.context = 0;
        u.c.free_id(Contexts, d.context);
        u.c.flush();
    }
    if (d.present) reinterpret_cast<HRESULT (WINAPI*)(HANDLE, const HANDLE*)>(d.kernel[15])(d.runtime.p, &d.present);
}
// In a 32-bit program who is called takes the parameters off the stack, so that their number matters.
template <typename... A>
void WINAPI nothing(Handle, A...) {}
void WINAPI no_direct_flip(Handle, Handle, Handle, UINT, BOOL* yes) { *yes = FALSE; }

template <int N, typename... A>
SIZE_T WINAPI missing(Handle, A...) {
    say("[pntd3d] device function %d is not implemented", N);
    return 64;
}
template <int N>
struct Fill {
    static void at(void** t) {
        if constexpr (N == AbandonCommandList) t[N] = fn(missing<N>);
        else if constexpr (N == CalcDeferredContextHandleSize) t[N] = fn(missing<N, UINT, void*>);
        else if constexpr (N == OpenResource || N == CreateCommandList || N == RecycleCreateCommandList) t[N] = fn(missing<N, const void*, Handle, Handle>);
        else t[N] = fn(missing<N, const void*>);  // the rest of those that are not written over
        if constexpr (N > 0) Fill<N - 1>::at(t);
    }
};

// ---- presenting ----

struct PresentArgs {  // DXGI_DDI_ARG_PRESENT
    Handle device, from;
    UINT from_sub;
    Handle to;
    UINT to_sub;
    void* context;
    UINT flags, interval;
};
struct PresentCallbackArgs {  // DXGIDDICB_PRESENT
    UINT from, to;
    void* dxgi;
    HANDLE context;
    UINT count;
    HANDLE more[64];
    UINT *more_from, *more_to;
    UINT size;
    void* data;
    BOOLEAN composition;
    BOOL override_interval;
    UINT interval;
};

struct Surface1 { Handle resource; UINT sub; };
struct Present1Args {  // DXGI_DDI_ARG_PRESENT1
    Handle device;
    const Surface1* from;
    UINT count;
    Handle to;
    UINT to_sub;
    void* context;
    UINT flags, interval;
};

// Validate and allocate before taking the lock for the whole batch. Allocation
// calls the runtime, and may itself flush under memory pressure.
HRESULT prepare_surface(Device& d, Resource& r, UINT sub) {
    if (r.buffer || r.staging || !r.has_subresource(sub) || sub % r.mips) return E_INVALIDARG;
    return r.surface ? S_OK : make_surface(d, r, nullptr);
}
HRESULT WINAPI present1(Present1Args* a) {
    if (!a->count || !a->from) return E_INVALIDARG;
    Device& d = dev(a->device);
    if (d.client->lost()) return kDeviceRemoved;
    for (UINT i = 0; i < a->count; ++i) {
        const auto& src = a->from[i];
        if (!src.resource.p) return E_INVALIDARG;
        if (HRESULT e = prepare_surface(d, *static_cast<Resource*>(src.resource.p), src.sub); e < 0) return e;
    }
    // One readback per source. Wait once, before writing even the first of a
    // DirectComposition batch. The kernel reads them all on the last callback.
    int spare;
    if (!d.pace.before(*d.client, spare)) return kDeviceRemoved;
    auto& r = *static_cast<Resource*>(a->from[a->count - 1].resource.p);
    {
        Use u(d);
        for (UINT i = 0; i < a->count; ++i)
            if (!static_cast<Resource*>(a->from[i].resource.p)->surface->reclaim(u.c)) return kDeviceRemoved;
        for (UINT i = 0; i < a->count; ++i) {
            const auto& src = a->from[i];
            const auto& image = *static_cast<Resource*>(src.resource.p);
            image.surface->copy_out(u.c, image.id, src.sub / image.mips, image.width, image.height);
        }
        const u32 serial = u.c.flush();
        if (u.c.lost()) return kDeviceRemoved;
        // ArmFrame gives a window flip its exact fence. The kernel also waits
        // for unarmed presents, so never wait for this submission here.
        if (a->count == 1 && !a->to.p) r.surface->lent = u.c.lend_frame(r.surface->allocation, serial);
        if (u.c.lost()) return kDeviceRemoved;
    }
    const LONGLONG sent = ticks();
    PresentCallbackArgs p;
    memset(&p, 0, sizeof p);
    p.from = r.surface->allocation;
    if (a->to.p) {
        auto* t = static_cast<Resource*>(a->to.p);
        p.to = t->surface ? t->surface->allocation : 0;
    }
    p.dxgi = a->context;
    p.context = d.present;
    const HRESULT e = reinterpret_cast<HRESULT (WINAPI*)(HANDLE, PresentCallbackArgs*)>(d.dxgi[0])(d.runtime.p, &p);
    if (e >= 0) d.retire_objects();
    d.pace.after(*d.client, sent, spare);
    return e;
}
HRESULT WINAPI present(PresentArgs* a) {
    Surface1 src{a->from, a->from_sub};
    Present1Args args{a->device, &src, 1, a->to, a->to_sub, a->context, a->flags, a->interval};
    return present1(&args);
}
struct RotateArgs { Handle device; const Handle* resources; UINT count; };
HRESULT WINAPI rotate(RotateArgs* a) {
    if (!a->count || !a->resources) return E_INVALIDARG;
    // A present copies, so the first buffer stays what is drawn to. The last one is now the frame that was shown: if the next one is
    // new in parts only, Direct3D takes from there what else has changed since the buffer was drawn to.
    auto &first = *static_cast<Resource*>(a->resources[0].p), &last = *static_cast<Resource*>(a->resources[a->count - 1].p);
    if (&first != &last && first.surface) last.shown = first.surface->memory, last.shown_busy = first.surface->serial;
    return S_OK;
}
struct GammaCaps { BOOL scale; float max, min; UINT points; float at[1025]; };
struct GammaArgs { Handle device; GammaCaps* caps; };
HRESULT WINAPI gamma_caps(GammaArgs* a) {
    a->caps->scale = FALSE, a->caps->max = 1, a->caps->min = 0, a->caps->points = 17;
    for (int i = 0; i < 17; ++i) a->caps->at[i] = float(i) / 16;
    return S_OK;
}
HRESULT WINAPI fine(void*) { return S_OK; }
struct ResidencyArgs { Handle device; const Handle* resources; UINT* status; SIZE_T count; };
HRESULT WINAPI residency(ResidencyArgs* a) {
    for (SIZE_T i = 0; i < a->count; ++i) a->status[i] = 1;  // fully resident
    return S_OK;
}
struct BltArgs { Handle device, to; UINT to_sub, left, top, right, bottom; Handle from; UINT from_sub, flags, rotate; };
HRESULT WINAPI blt(BltArgs* a) {
    Use u(a->device);
    auto &t = *static_cast<Resource*>(a->to.p), &f = *static_cast<Resource*>(a->from.p);
    if (f.samples > 1 && t.samples == 1) return resolve_image(u, t, a->to_sub, f, a->from_sub, 0);
    copy_part(u, t, a->to_sub, a->left, a->top, 0, f, a->from_sub, nullptr);
    return S_OK;
}

struct Blt1Args { Handle device, to; UINT to_sub, left, top, right, bottom; Handle from; UINT from_sub, from_left, from_top, from_right, from_bottom, flags, rotate; };
HRESULT WINAPI blt1(Blt1Args* a) {
    Use u(a->device);
    Box b{INT(a->from_left), INT(a->from_top), 0, INT(a->from_right), INT(a->from_bottom), 1};
    copy_part(u, *static_cast<Resource*>(a->to.p), a->to_sub, a->left, a->top, 0, *static_cast<Resource*>(a->from.p), a->from_sub, &b);
    return S_OK;
}
struct ReclaimArgs { Handle device; const Handle* resources; BOOL* discarded; UINT count; };
HRESULT WINAPI reclaim(ReclaimArgs* a) {  // what was offered is still there: nobody took it
    for (UINT i = 0; a->discarded && i < a->count; ++i) a->discarded[i] = FALSE;
    return S_OK;
}

// ---- video ----

// The phone's GPU decodes and converts no video here, and says so: players then decode on the processor and draw the
// pictures as textures. All they need for that is a device.
HRESULT WINAPI no_video(Handle) { return E_NOTIMPL; }
SIZE_T WINAPI small(Handle, const void*) { return 64; }
void WINAPI no_profiles(Handle, UINT* n) { *n = 0; }
void WINAPI no_decoder_format(Handle, const GUID*, UINT, BOOL* yes) { *yes = FALSE; }
void WINAPI no_configs(Handle, const void*, UINT* n) { *n = 0; }
void WINAPI no_processor_format(Handle, Handle, UINT, UINT* what) { *what = 0; }
void WINAPI no_processor(Handle, Handle, UINT* caps) { memset(caps, 0, 9 * sizeof *caps); }
HRESULT WINAPI no_protection(Handle, const GUID*, const GUID*, void*) { return HRESULT(0x8876087A); }

void WINAPI no_capabilities(Handle, UINT, UINT size, void* data) { memset(data, 0, size); }
struct ConversionArgs { UINT from, from_colors, to, to_colors; BOOL supported; };
void WINAPI no_conversion(Handle, Handle, ConversionArgs* a) { a->supported = FALSE; }
void WINAPI no_private_data(Handle, const GUID*, const GUID*, const GUID*, UINT* in, UINT* out) { *in = *out = 0; }

struct VideoInput { BOOL relocate; void** funcs; };
HRESULT WINAPI sub_object(Handle, UINT id, SIZE_T size, void* in, SIZE_T, void*) {
    if ((id != 2 && id != 3) || size < sizeof(VideoInput)) {
        say("[pntd3d] no part %u, asked with %u bytes", id, unsigned(size));
        return E_NOTIMPL;
    }
    void** t = static_cast<VideoInput*>(in)->funcs;
    for (int i = 0; i < (id == 3 ? kVideoFunctions2 : kVideoFunctions); ++i) t[i] = fn(no_video);
    for (int i : {7, 14, 22, 48, 51, 54, 60, 71}) t[i] = fn(small);  // CalcPrivate...Size
    t[VideoDecoderProfileCount] = fn(no_profiles);
    t[CheckVideoDecoderFormat] = fn(no_decoder_format);
    t[VideoDecoderConfigCount] = t[VideoDecoderBufferTypeCount] = fn(no_configs);
    t[CheckVideoProcessorFormat] = fn(no_processor_format);
    t[VideoProcessorCaps] = fn(no_processor);
    t[ContentProtectionCaps] = fn(no_protection);
    if (id == 3) {
        t[QueryVideoCapabilities] = fn(no_capabilities);
        t[CheckVideoProcessorFormatConversion] = fn(no_conversion);
        t[GetCryptoSessionPrivateDataSize] = fn(no_private_data);
    }
    return S_OK;
}

// ---- the adapter ----

// D3D11_1_DDI_INTERFACE_VERSION of the WDK's d3d10umddi.h: major 11, minor 15. Its build is 0.
constexpr UINT k11_1 = 11 << 16 | 15;
// D3DWDDM2_0_DDI_INTERFACE_VERSION: minor 32, build 9. Only drivers with it get fences that programs wait for (CreateFence),
// which is what new programs share textures with.
constexpr UINT k2_0 = 11 << 16 | 32;

SIZE_T WINAPI size_device(Handle, const UINT*) { return sizeof(Device); }

HRESULT WINAPI create_device(Handle, CreateDeviceArgs* a) {
    Client* client = Client::get();
    if (!client) return E_FAIL;
    auto& d = *static_cast<Device*>(a->device.p);
    memset(static_cast<void*>(&d), 0, sizeof d);
    d.client = client;
    d.runtime = a->runtime;
    d.core = a->core;
    d.kernel = a->kernel;
    d.callbacks = a->core_callbacks;
    // pfnPerformAmortizedProcessingCb has the same slot in D3D11 and WDDM 2.0.
    if (a->interface_version >= (11u << 16) && d.callbacks)
        d.process = reinterpret_cast<decltype(d.process)>(d.callbacks[34]);
    {
        Locked l(*client);
        if (client->lost()) return kDeviceRemoved;
        d.context = client->new_id(Contexts);
    }
    struct {
        UINT node, engine, flags;
        void* data;
        UINT size;
        HANDLE context;
        void* commands; UINT commands_size; void* allocations; UINT allocations_size; void* patches; UINT patches_size;
        u64 address;
    } ctx = {};
    HRESULT e = reinterpret_cast<HRESULT (WINAPI*)(HANDLE, void*)>(d.kernel[14])(d.runtime.p, &ctx);
    if (e < 0) return e;
    d.present = ctx.context;

    void** t = a->funcs;
    const bool newest = a->interface_version >= k2_0;
    if (newest) Fill<kFunctions - 1>::at(t);
    else if (a->interface_version >= k11_1) Fill<kFunctions11_1 - 1>::at(t);
    else Fill<Discard - 1>::at(t);
    const bool later = a->interface_version >= k11_1;
    t[DefaultConstantBufferUpdateSubresourceUP] = t[ResourceUpdateSubresourceUP] = later ? fn(update1) : fn(update);
#define STAGE(p, S)                                                       \
    t[p##SetConstantBuffers] = later ? fn(set_constants<S>) : fn(set_constants0<S>); \
    t[p##SetShaderResources] = fn(set_slots<Op::Textures, S>);            \
    t[p##SetSamplers] = fn(set_slots<Op::Samplers, S>);                   \
    t[p##SetShader] = fn(set_shader<S>);                                  \
    t[p##SetShaderWithIfaces] = fn(set_shader_ifaces<S>);
    STAGE(Vs, VS) STAGE(Ps, PS) STAGE(Gs, GS) STAGE(Hs, HS) STAGE(Ds, DS) STAGE(Cs, CS)
#undef STAGE
    t[DrawIndexed] = fn(draw_indexed);
    t[Draw] = fn(draw);
    t[DrawIndexedInstanced] = fn(draw_indexed_instanced);
    t[DrawInstanced] = fn(draw_instanced);
    t[DrawIndexedInstancedIndirect] = fn(draw_indexed_indirect);
    t[DrawInstancedIndirect] = fn(draw_indirect);
    t[DrawAuto] = fn(draw_auto);
    t[Dispatch] = fn(dispatch);
    t[DispatchIndirect] = fn(dispatch_indirect);
    for (int i : {DynamicIABufferMapNoOverwrite, DynamicConstantBufferMapDiscard, DynamicIABufferMapDiscard, DynamicResourceMapDiscard, StagingResourceMap, ResourceMap})
        t[i] = fn(map);
    for (int i : {DynamicIABufferUnmap, DynamicConstantBufferUnmap, DynamicResourceUnmap, StagingResourceUnmap, ResourceUnmap}) t[i] = fn(unmap);
    t[ResourceIsStagingBusy] = fn(staging_busy);
    t[IaSetInputLayout] = fn(set_layout);
    t[IaSetVertexBuffers] = fn(set_vertex_buffers);
    t[IaSetIndexBuffer] = fn(set_index_buffer);
    t[IaSetTopology] = fn(set_topology);
    t[SetRenderTargets] = fn(set_targets);
    t[SetBlendState] = fn(set_blend);
    t[SetDepthStencilState] = fn(set_depth);
    t[SetRasterizerState] = fn(set_raster);
    t[SetViewports] = fn(set_viewports);
    t[SetScissorRects] = fn(set_scissors);
    t[SoSetTargets] = fn(set_streams);
    t[CsSetUnorderedAccessViews] = fn(set_uavs);
    t[QueryBegin] = fn(begin_query);
    t[QueryEnd] = fn(end_query);
    t[QueryGetData] = fn(query_data);
    t[SetPredication] = fn(set_predicate);
    t[ResourceCopyRegion] = t[ResourceConvertRegion] = later ? fn(copy_region1) : fn(copy_region);
    t[ResourceCopy] = t[ResourceConvert] = fn(copy);
    t[ResourceResolveSubresource] = fn(resolve);
    t[ClearRenderTargetView] = fn(clear_target);
    t[ClearDepthStencilView] = fn(clear_depth);
    t[ClearUnorderedAccessViewUint] = fn(clear_uav<1>);
    t[ClearUnorderedAccessViewFloat] = fn(clear_uav<0>);
    t[Flush] = later ? fn(flush1) : fn(flush);
    t[GenMips] = fn(generate_mips);
    t[CopyStructureCount] = fn(copy_count);
    t[ResourceReadAfterWriteHazard] = fn(nothing<Handle>);
    t[ShaderResourceViewReadAfterWriteHazard] = fn(nothing<Handle, Handle>);
    t[SetTextFilterSize] = fn(nothing<UINT, UINT>);
    t[SetResourceMinLOD] = fn(nothing<Handle, float>);
    t[RelocateDeviceFuncs] = fn(relocate);
    t[CalcPrivateResourceSize] = fn(size_resource);
    t[CreateResource] = fn(create_resource);
    t[DestroyResource] = fn(destroy_resource);
    t[CalcPrivateOpenedResourceSize] = fn(size_opened);
    t[OpenResource] = fn(open_resource);
    t[CalcPrivateShaderResourceViewSize] = t[CalcPrivateRenderTargetViewSize] = t[CalcPrivateDepthStencilViewSize] = t[CalcPrivateUnorderedAccessViewSize] = fn(size_view);
    void (WINAPI* views[])(Handle, const ViewArgs*, Handle, Handle) = {create_view<ViewKind::Texture>, create_view<ViewKind::Target>, create_view<ViewKind::Depth>, create_view<ViewKind::Uav>};
    t[CreateShaderResourceView] = fn(views[0]);
    t[CreateRenderTargetView] = fn(views[1]);
    t[CreateDepthStencilView] = fn(views[2]);
    t[CreateUnorderedAccessView] = fn(views[3]);
    t[DestroyShaderResourceView] = t[DestroyRenderTargetView] = t[DestroyDepthStencilView] = t[DestroyUnorderedAccessView] = fn(destroy_view);
    t[CalcPrivateElementLayoutSize] = t[CalcPrivateBlendStateSize] = t[CalcPrivateDepthStencilStateSize] = t[CalcPrivateRasterizerStateSize] = t[CalcPrivateSamplerSize] = fn(size_small);
    t[CreateElementLayout] = fn(create_layout);
    t[DestroyElementLayout] = fn(destroy_small<Layouts, Op::DestroyLayout>);
    t[CreateBlendState] = later ? fn(create_blend<TargetBlendArgs1>) : fn(create_blend<TargetBlendArgs>);
    t[DestroyBlendState] = fn(destroy_small<Blends, Op::DestroyBlend>);
    t[CreateDepthStencilState] = fn(create_depth);
    t[DestroyDepthStencilState] = fn(destroy_small<Depths, Op::DestroyDepth>);
    t[CreateRasterizerState] = later ? fn(create_raster<RasterArgs1>) : fn(create_raster<RasterArgs>);
    t[DestroyRasterizerState] = fn(destroy_small<Rasters, Op::DestroyRaster>);
    t[CreateSampler] = fn(create_sampler);
    t[DestroySampler] = fn(destroy_small<Samplers, Op::DestroySampler>);
    t[CalcPrivateShaderSize] = t[CalcPrivateTessellationShaderSize] = fn(size_shader);
    t[CreateVertexShader] = t[CreatePixelShader] = t[CreateGeometryShader] = t[CreateHullShader] = t[CreateDomainShader] = fn(create_shader);
    t[CreateComputeShader] = fn(create_compute_shader);
    t[CalcPrivateGeometryShaderWithStreamOutput] = fn(size_geometry);
    t[CreateGeometryShaderWithStreamOutput] = fn(create_geometry);
    t[DestroyShader] = fn(destroy_small<Shaders, Op::DestroyShader>);
    t[CalcPrivateQuerySize] = fn(size_query);
    t[CreateQuery] = fn(create_query);
    t[DestroyQuery] = fn(destroy_query);
    t[CheckFormatSupport] = fn(format_support);
    t[CheckMultisampleQualityLevels] = fn(sample_quality);
    t[CheckCounterInfo] = fn(counter_info);
    t[CheckCounter] = fn(check_counter);
    t[CheckDeferredContextHandleSizes] = fn(deferred_sizes);
    t[DestroyDevice] = fn(destroy_device);
    if (later) {
        t[Discard] = fn(nothing<UINT, Handle, const RECT*, UINT>);
        t[AssignDebugBinary] = fn(nothing<Handle, UINT, const void*>);
        t[DynamicConstantBufferMapNoOverwrite] = fn(map);
        t[CheckDirectFlipSupport] = fn(no_direct_flip);
        t[ClearView] = fn(clear_view);
        if (a->sub_object) *static_cast<void**>(a->sub_object) = fn(sub_object);
    }
    if (newest) {
        t[CheckMultisampleQualityLevels] = fn(sample_quality2);
        t[SetMarker] = fn(nothing<>);
        t[SetMarkerMode] = fn(nothing<UINT, UINT>);
        t[SetHardwareProtection] = fn(nothing<Handle, BOOL>);
        t[SetHardwareProtectionState] = fn(nothing<BOOL>);
        t[Flush] = fn(flush2);
        t[GetResourceLayout] = fn(no_layout);
        t[RetrieveShaderComment] = fn(no_comment);
    }

    d.dxgi = reinterpret_cast<void**>(a->dxgi.callbacks);
    void** g = a->dxgi.funcs;
    g[0] = fn(present);
    g[1] = fn(gamma_caps);
    g[2] = fn(fine);       // SetDisplayMode
    g[3] = fn(fine);       // SetResourcePriority
    g[4] = fn(residency);
    g[5] = fn(rotate);
    g[6] = fn(blt);
    g[7] = fn(fine);       // ResolveSharedResource
    if (later) {
        g[8] = fn(blt1);
        g[9] = fn(fine);   // OfferResources
        g[10] = fn(reclaim);
        for (int i = 11; i < 15; ++i) g[i] = fn(no_video);  // planes of a screen
    }
    if (newest) {
        g[15] = fn(no_video);
        g[16] = fn(present1);
        g[17] = fn(no_video);  // CheckPresentDurationSupport
        for (int i = 18; i < 21; ++i) g[i] = fn(no_video);  // TrimResidencySet, planes in other color spaces
    }
    return S_OK;
}

HRESULT WINAPI close_adapter(Handle) { return S_OK; }
HRESULT WINAPI versions(Handle, UINT32* n, UINT64* v) {
    if (v && *n >= 1) v[0] = 0x000B000A00020009;  // Direct3D 11.0
    if (v && *n >= 2) v[1] = u64(k11_1) << 32;
    if (v && *n >= 3) v[2] = u64(k2_0) << 32 | 9 << 16;
    *n = 3;
    return S_OK;
}
HRESULT WINAPI caps(Handle, const CapsArgs* a) {
    memset(a->data, 0, a->size);
    const bool more = Client::get()->header().level_11_1;
    if (a->type == 130) *static_cast<UINT*>(a->data) = more ? 0xF : 0x7;  // 3DPIPELINESUPPORT: 10.0, 10.1, 11.0, 11.1
    if (a->type == 131) *static_cast<UINT*>(a->data) = more;              // D3D11_OPTIONS: logic operations, without which there is no 11.1
    // ARCHITECTURE_INFO: it draws in tiles. Direct2D asks for that before it draws with more samples than its target has, which 11.1
    // promises and no phone's GPU can do.
    if (a->type == 132) *static_cast<UINT*>(a->data) = 1;
    if (a->type == 145) *static_cast<UINT*>(a->data) = 1;    // MEMORY_ARCHITECTURE: one memory for both
    if (a->type == 153) *static_cast<UINT*>(a->data) = 40;   // GPUVA_CAPS: address bits of a resource
    if (a->type == 129) *static_cast<UINT*>(a->data) = 0x2;  // SHADER: compute shaders
    return S_OK;
}

}  // namespace

extern "C" HRESULT WINAPI OpenAdapter10_2(OpenAdapterArgs* a) {
    if (!Client::get()) return E_FAIL;
    *a->funcs = {size_device, create_device, close_adapter, versions, caps};
    a->adapter.p = a;
    return S_OK;
}
