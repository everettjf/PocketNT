// From driver/umd: c++ -std=c++17 -Itests tests/device_loss_test.cpp -o device_loss_test && ./device_loss_test
#include "../client.cpp"
#include "../main.cpp"

namespace {
struct Shared {
    Header h;
    u8 gap[kHeader - sizeof(Header)];
    u8 ring[kRingSize];
} shared;
Header& hdr = shared.h;
alignas(256) u8 storage[4096];  // Large slices are used for pressure accounting only.
bool deny_memory, disconnected;
u32 probes, waits, arenas;
HRESULT reported;

LONG fake_escape(const KmtEscape* k) {
    assert(k->adapter == kGpuAdapter && k->size == sizeof(Escape));
    auto& e = *static_cast<Escape*>(k->data);
    assert(e.magic == Escape::kMagic);
    switch (e.op) {
    case Escape::Connect: e.p = uintptr_t(&shared); return 0;
    case Escape::AddArena:
        if (deny_memory) return -1;
        e.b = ++arenas;
        e.p = uintptr_t(storage);
        return 0;
    case Escape::Wake: return 0;
    case Escape::Wait:
        if (!e.b) {
            ++probes;
            if (hdr.submitted) assert(e.a == hdr.submitted && e.p == Escape::kPollSubmission);
            else assert(e.a == hdr.submitted + 1 && !e.p);
            if (!disconnected) return 0x102;  // STATUS_TIMEOUT
        } else {
            ++waits;
            assert(disconnected);
        }
        hdr.lost = 1;
        return -1;
    default: assert(false); return -1;
    }
}

void on_error(Handle, HRESULT e) { reported = e; }

struct Fixture {
    Client c = *Client::get();  // Each test starts with a copy of the empty client.
    void* callbacks[1] = {fn(on_error)};
    Device d{};
    Handle h{&d};
    Fixture() {
        hdr = {};
        probes = waits = arenas = 0;
        deny_memory = disconnected = false;
        reported = S_OK;
        d.client = &c;
        d.callbacks = callbacks;
    }
    // Publish short batches for inspection without submitting them.
    u32 head() {
        c.wake();
        return hdr.head;
    }
};

// Check the wire command, including that the first call really sent it.
template <typename T, typename F>
const T& expect_once(Fixture& f, Op op, F bind) {
    const u32 at = f.head();
    bind();
    assert(f.head() == at + sizeof(T));
    auto& k = *reinterpret_cast<const T*>(shared.ring + at);
    assert(k.op == op && k.size == sizeof(T));
    bind();
    assert(f.head() == at + sizeof(T));
    return k;
}

void test_pipeline_bindings() {
    Fixture f;
    expect_once<ObjectCmd>(f, Op::Layout, [&] { set_layout(f.h, {}); });
    Numbered layout{7};
    expect_once<ObjectCmd>(f, Op::Layout, [&] { set_layout(f.h, {&layout}); });
    expect_once<ObjectCmd>(f, Op::Layout, [&] { set_layout(f.h, {}); });
    expect_once<ObjectCmd>(f, Op::Shader, [&] { set_shader<PS>(f.h, {}); });
    expect_once<ObjectCmd>(f, Op::Shader, [&] { set_shader<VS>(f.h, {}); });

    Numbered shader{}, raster{}, depth{}, blend{};
    const UINT code[] = {0x00010040, 3, 0x0100003E};
    RasterArgs r{};
    DepthArgs d{};
    BlendArgs<TargetBlendArgs> b{};
    for (int i = 0; i < 2; ++i) {
        // The second pass reuses both the runtime storage and the freed IDs.
        create_shader(f.h, code, {&shader}, {}, nullptr);
        create_raster(f.h, &r, {&raster}, {});
        create_depth(f.h, &d, {&depth}, {});
        create_blend(f.h, &b, {&blend}, {});
        assert(shader.id == 1 && raster.id == 1 && depth.id == 1 && blend.id == 1);
        auto& vs = expect_once<ObjectCmd>(f, Op::Shader, [&] { set_shader<VS>(f.h, {&shader}); });
        assert(vs.id == shader.id && vs.value == VS);
        expect_once<ObjectCmd>(f, Op::Raster, [&] { set_raster(f.h, {&raster}); });
        expect_once<ObjectCmd>(f, Op::DepthState, [&] { set_depth(f.h, {&depth}, 5); });
        expect_once<BlendStateCmd>(f, Op::Blend, [&] { set_blend(f.h, {&blend}, nullptr, ~0u); });
        if (!i) {
            destroy_small<Shaders, Op::DestroyShader>(f.h, {&shader});
            destroy_small<Rasters, Op::DestroyRaster>(f.h, {&raster});
            destroy_small<Depths, Op::DestroyDepth>(f.h, {&depth});
            destroy_small<Blends, Op::DestroyBlend>(f.h, {&blend});
        }
    }
    auto& changed = expect_once<ObjectCmd>(f, Op::DepthState, [&] { set_depth(f.h, {&depth}, 6); });
    assert(changed.value == 6);
    float factor[] = {1, 1, 1, 1};
    draw(f.h, 3, 0);
    flush(f.h);
    const u32 head = f.head();
    set_shader_ifaces<VS>(f.h, {&shader}, 0, nullptr, nullptr);
    set_blend(f.h, {&blend}, factor, ~0u);
    assert(f.head() == head);
    expect_once<BlendStateCmd>(f, Op::Blend, [&] { set_blend(f.h, {&blend}, factor, 1); });
    factor[3] = 0.0f;
    expect_once<BlendStateCmd>(f, Op::Blend, [&] { set_blend(f.h, {&blend}, factor, 1); });
    factor[3] = -0.0f;
    auto& k = expect_once<BlendStateCmd>(f, Op::Blend, [&] { set_blend(f.h, {&blend}, factor, 1); });
    assert(k.mask == 1 && !memcmp(k.factor, factor, sizeof factor));
}

void test_viewport_and_scissor() {
    Fixture f;
    float v[2][6] = {{0, 0, 128, 128, 0, 1}, {1, 1, 32, 32, 0, 1}};
    RECT r[2] = {{0, 0, 128, 128}, {1, 1, 33, 33}};
    auto viewport = [&] { set_viewports(f.h, 1, 0, v); };
    auto scissor = [&] { set_scissors(f.h, 1, 0, r); };
    expect_once<ViewportsCmd>(f, Op::Viewports, viewport);
    expect_once<ScissorsCmd>(f, Op::Scissors, scissor);
    v[0][5] = 0.5f;
    r[0].bottom = 64;
    expect_once<ViewportsCmd>(f, Op::Viewports, viewport);
    expect_once<ScissorsCmd>(f, Op::Scissors, scissor);
    for (UINT n : {2u, 0u}) {
        expect_once<ViewportsCmd>(f, Op::Viewports, [&] { set_viewports(f.h, n, 0, n ? v : nullptr); });
        expect_once<ScissorsCmd>(f, Op::Scissors, [&] { set_scissors(f.h, n, 0, n ? r : nullptr); });
        expect_once<ViewportsCmd>(f, Op::Viewports, viewport);
        expect_once<ScissorsCmd>(f, Op::Scissors, scissor);
    }
}

void test_binding_contexts() {
    Fixture f;
    f.d.context = f.c.new_id(Contexts);
    Device other{};
    other.client = &f.c;
    other.context = f.c.new_id(Contexts);
    set_topology(f.h, 3);
    u32 at = f.head();
    set_topology({&other}, 3);
    assert(f.head() == at + sizeof(ContextCmd) + sizeof(ObjectCmd));
    expect_once<ObjectCmd>(f, Op::Topology, [&] { set_topology({&other}, 5); });
    at = f.head();
    set_topology(f.h, 3);
    auto& back = *reinterpret_cast<const ContextCmd*>(shared.ring + at);
    assert(f.head() == at + sizeof(ContextCmd) && back.op == Op::Context && back.id == f.d.context && !back.end);

    destroy_device(f.h);
    Device fresh{};
    fresh.client = &f.c;
    fresh.context = f.c.new_id(Contexts);
    assert(fresh.context == f.d.context);
    at = f.head();
    set_topology({&fresh}, 3);
    assert(f.head() == at + sizeof(ContextCmd) + sizeof(ObjectCmd));
}

void test_binding_loss() {
    Fixture f;
    set_topology(f.h, 3);
    const u32 at = f.head();
    hdr.lost = 1;
    for (UINT t : {3u, 5u}) {  // a cache hit and a change
        reported = S_OK;
        set_topology(f.h, t);
        assert(reported == kDeviceRemoved && f.head() == at);
    }
}

void test_repeated_counter_reset() {
    Fixture f;
    Resource r{};
    ViewObject v{1, ViewKind::Uav, &r, {1, 0, 4, Upload}};
    Handle h{&v};
    UINT count = 0;
    const u32 at = f.head();
    for (int i = 0; i < 2; ++i) {
        set_targets(f.h, nullptr, 0, 0, {}, &h, &count, 0, 1, 0, 1);
        set_uavs(f.h, 0, 1, &h, &count);
    }
    assert(f.head() == at + 2 * (sizeof(TargetsCmd) + sizeof(UavsCmd)) && r.gpu_writes);
}

void test_transfer_ranges() {
    Fixture f;
    Resource image{};
    image.id = 7, image.width = image.height = 8, image.format = 71;
    image.depth = image.samples = 1, image.layers = 2, image.mips = 4;
    u8 pixels[32] = {1, 2, 3, 4};
    Box outside{-4, 0, 0, 4, 4, 1};
    update(f.h, {&image}, 0, &outside, pixels, 16, 0);
    assert(reported == E_INVALIDARG && !f.head());
    update(f.h, {&image}, 8, nullptr, pixels, 16, 0);
    update(f.h, {&image}, 0, nullptr, pixels, 8, 0);  // two blocks per row
    assert(!f.head() && !arenas);

    reported = S_OK;
    Box padded{0, 0, 0, 4, 4, 1};
    update(f.h, {&image}, 7, &padded, pixels, 8, 0);
    auto& k = *reinterpret_cast<const TransferCmd*>(shared.ring);
    assert(reported == S_OK && f.head() == sizeof k && k.op == Op::ImageUpload && k.image == 7);
    assert(k.layer == 1 && k.mip == 3 && k.w == 1 && k.h == 1 && k.row_pitch == 8 && k.slice_pitch == 8);
    assert(!memcmp(storage + k.at.offset, pixels, 8));
    copy_region(f.h, {&image}, 0, 4, 0, 0, {&image}, 4, nullptr);
    assert(reported == E_INVALIDARG && f.head() == sizeof k);
}

void test_bc_copy() {
    for (UINT format : {71u, 98u}) {  // BC1 and BC7, eight and sixteen bytes per block
        Fixture f;
        Resource bc{};
        bc.id = 1, bc.format = format, bc.width = 8, bc.height = 4;
        bc.depth = bc.mips = bc.layers = bc.samples = 1;
        Resource plain = bc;
        plain.id = 2, plain.format = format == 71 ? 17 : 3, plain.width = 2, plain.height = 1;
        hdr.formats[format] = Sampled | Filtered;

        // One block at a nonzero offset in each direction. The wire extent is in source texels.
        Box last{4, 0, 0, 8, 4, 1}, first{0, 0, 0, 1, 1, 1};
        copy_region(f.h, {&plain}, 0, 1, 0, 0, {&bc}, 0, &last);
        auto& a = *reinterpret_cast<const CopyImageCmd*>(shared.ring);
        assert(reported == S_OK && f.head() == sizeof a && a.op == Op::CopyImage);
        assert(a.from == bc.id && a.to == plain.id && a.fx == 4 && a.x == 1 && a.w == 4 && a.h == 4);
        copy_region(f.h, {&bc}, 0, 4, 0, 0, {&plain}, 0, &first);
        auto& b = *reinterpret_cast<const CopyImageCmd*>(shared.ring + sizeof a);
        assert(reported == S_OK && f.head() == sizeof a + sizeof b && b.op == Op::CopyImage);
        assert(b.from == plain.id && b.to == bc.id && !b.fx && b.x == 4 && b.w == 1 && b.h == 1);

        auto reject = [&](Resource& dst, Resource& src, UINT x = 0) {
            const u32 at = f.head();
            reported = S_OK;
            copy_region(f.h, {&dst}, 0, x, 0, 0, {&src}, 0, nullptr);
            assert(reported == E_INVALIDARG && f.head() == at);
        };
        reject(bc, plain, 4);  // two texels need eight destination pixels
        reject(plain, bc, 1);
        Resource incompatible = plain;
        incompatible.format = format == 71 ? 3 : 17;  // wrong number of bytes per block
        reject(bc, incompatible);
        if (format == 71) {
            incompatible.format = 20;  // D32_FLOAT_S8X24_UINT also takes eight bytes
            reject(incompatible, bc);
        }
        Resource partial = bc;
        partial.width = 6;
        reject(plain, partial);
        Resource other = bc;
        other.id = 3, other.format = format == 71 ? 80 : 77;  // same block size, different family
        hdr.formats[format] |= NoBuffers;
        reject(plain, bc);
        reject(bc, plain);
        reject(bc, other);
        hdr.formats[other.format] = Sampled | NoBuffers;
        reject(other, bc);

        other.format = format + 1;  // the sRGB alias still has compatible storage
        hdr.formats[other.format] = Sampled | NoBuffers;
        reported = S_OK;
        const u32 at = f.head();
        copy(f.h, {&other}, {&bc});
        assert(reported == S_OK && f.head() == at + sizeof(CopyImageCmd));
    }
}

void test_bc_staging_copy() {
    Fixture f;
    Resource bc{};
    bc.id = 1, bc.format = 71, bc.width = 8, bc.height = 4;
    bc.depth = bc.mips = bc.layers = bc.samples = 1;
    Resource raw = bc;
    raw.id = 0, raw.format = 17, raw.width = 2, raw.height = 1;
    raw.staging = true, raw.memory = f.c.take(64, Readback);
    hdr.formats[bc.format] = Sampled | NoBuffers;
    copy(f.h, {&raw}, {&bc});  // decoded texels cannot be read back as the original blocks
    assert(reported == E_INVALIDARG && !f.head() && !raw.busy);

    reported = S_OK;
    copy(f.h, {&bc}, {&raw});  // the decoder can consume the original blocks on upload
    auto& up = *reinterpret_cast<const TransferCmd*>(shared.ring);
    assert(reported == S_OK && f.head() == sizeof up && up.op == Op::ImageUpload);
    assert(up.image == bc.id && up.w == 8 && up.h == 4 && up.row_pitch == 64);
    hdr.formats[bc.format] = Sampled | Filtered;
    copy(f.h, {&raw}, {&bc});
    auto& down = *reinterpret_cast<const TransferCmd*>(shared.ring + sizeof up);
    assert(reported == S_OK && f.head() == sizeof up + sizeof down && down.op == Op::ImageReadback);
    assert(down.image == bc.id && down.w == 8 && down.h == 4 && down.row_pitch == 64);

    Resource packed = bc, plain = raw;
    packed.staging = true, packed.memory = f.c.take(64, Readback);
    plain.staging = false, plain.id = 2;
    const u32 at = f.head();
    copy(f.h, {&plain}, {&packed});
    auto& unpack = *reinterpret_cast<const TransferCmd*>(shared.ring + at);
    assert(reported == S_OK && f.head() == at + sizeof unpack && unpack.op == Op::ImageUpload);
    assert(unpack.image == plain.id && unpack.w == 2 && unpack.h == 1 && unpack.row_pitch == 64);
}

void test_planar_support() {
    for (UINT format : {103u, 104u, 105u}) {
        Fixture f;
        const UINT y = format == 103 ? 61 : 56, uv = format == 103 ? 49 : 35;
        auto support = [&](UINT which) {
            UINT caps = 0;
            format_support(f.h, which, &caps);
            return caps;
        };
        constexpr u8 full = Sampled | Filtered | Target | Blendable | Depth | Vertex | Storage;
        hdr.max_samples = 0xE;
        hdr.formats[y] = hdr.formats[uv] = Sampled | Filtered;
        assert(support(format) == 1);
        hdr.formats[y] = hdr.formats[uv] = full;
        assert(support(format) == 1);  // SHADER_SAMPLE only, even if both planes support other uses
        assert(support(y) & 0x400);  // a regular typed buffer view is unaffected
        hdr.formats[65] = Sampled | Filtered | NoBuffers;  // swizzled A8, not a decoded BC image
        assert(support(65) == (1 | 0x4000));
        for (UINT plane : {y, uv}) {
            for (u8 partial : {u8(0), u8(Sampled), u8(Filtered)}) {
                hdr.formats[plane] = partial;
                assert(support(format) == 0x80000000u);
            }
            hdr.formats[plane] = full;
        }
    }
}

void test_planar_layout() {
    for (UINT format : {103u, 104u, 105u}) {
        Fixture f;
        Resource r{};
        MipInfo mip{6, 10, 1};  // even but not a multiple of four
        CreateResourceArgs a{};
        a.mips = &mip, a.dimension = kTexture2D, a.format = format, a.layers = 2;
        auto reject = [&](MipInfo size, UINT dimension = kTexture2D, UINT levels = 1, UINT samples = 1) {
            CreateResourceArgs bad = a;
            bad.mips = &size, bad.dimension = dimension, bad.levels = levels, bad.samples = samples;
            reported = S_OK;
            create_resource(f.h, &bad, {&r}, {});
            assert(reported == E_INVALIDARG && !r.memory && !r.id && !r.colors && !arenas && !f.head());
        };
        for (UINT dim : {kBuffer, kBufferEx, kTexture1D, kTexture3D, kCube}) reject(mip, dim);
        reject({5, 10, 1});
        reject({6, 9, 1});
        reject({6, 10, 2});
        reject(mip, kTexture2D, 2);
        reject(mip, kTexture2D, 1, 2);
        a.usage = kStaging;
        reject(mip, kTexture2D, 2);

        reported = S_OK;
        Resource staging{};
        create_resource(f.h, &a, {&staging}, {});
        assert(reported == S_OK && staging.memory && !f.head());
        Mapped second{};
        map(f.h, {&staging}, 1, 1, 0, &second);
        assert(reported == S_OK && second.row == 64 && second.slice == 15 * second.row);
        assert(second.data == f.c.at(staging.memory) + second.slice && staging.bytes == 2 * second.slice);
        unmap(f.h, {&staging}, 1);

        a.usage = 0, a.bind = 8;
        create_resource(f.h, &a, {&r}, {});
        assert(reported == S_OK && f.head() == 2 * sizeof(ImageCmd));
        const auto& y = *reinterpret_cast<const ImageCmd*>(shared.ring);
        const auto& uv = *reinterpret_cast<const ImageCmd*>(shared.ring + sizeof y);
        assert(y.op == Op::CreateImage && uv.op == Op::CreateImage && y.id == r.id && uv.id == r.colors && y.id != uv.id);
        assert(y.width == 6 && y.height == 10 && uv.width == 3 && uv.height == 5);
        assert(y.layers == 2 && uv.layers == 2 && y.mips == 1 && uv.mips == 1 && y.samples == 1 && uv.samples == 1);
        assert(y.format == (format == 103 ? 61u : 56u) && uv.format == (format == 103 ? 49u : 35u));
    }
}

void test_mapped_texture() {
    Fixture f;
    Resource r{};
    MipInfo mip{4096, 4096, 1};
    CreateResourceArgs a{};
    a.mips = &mip, a.dimension = kTexture2D, a.usage = kStaging, a.format = 2, a.layers = 16;
    create_resource(f.h, &a, {&r}, {});  // the array takes exactly 4 GiB
    assert(reported == E_OUTOFMEMORY && !r.memory && !arenas && !f.head());

    mip.w = 16383, mip.h = 16384, a.layers = 1;  // only the aligned slice reaches 4 GiB
    for (UINT usage : {kDynamic, kStaging}) {
        reported = S_OK;
        a.usage = usage;
        create_resource(f.h, &a, {&r}, {});
        assert(reported == E_OUTOFMEMORY && !r.memory && !r.id && !arenas && !f.head());
    }

    reported = S_OK;
    f.c.take(256, Readback);  // force an offset not divisible by 12
    mip.w = mip.h = 2, a.format = 6, a.usage = kStaging;
    create_resource(f.h, &a, {&r}, {});
    u8 data[48] = {};
    data[24] = 65;
    update(f.h, {&r}, 0, nullptr, data, 24, 0);
    Mapped m{};
    map(f.h, {&r}, 0, 1, 0, &m);
    assert(reported == S_OK && !f.head() && m.row == 192 && static_cast<u8*>(m.data)[m.row] == 65);
    unmap(f.h, {&r}, 0);
    Resource dst = r;
    dst.staging = false, dst.id = 9;
    copy(f.h, {&dst}, {&r});
    auto& k = *reinterpret_cast<const TransferCmd*>(shared.ring);
    assert(f.head() == sizeof k && k.op == Op::ImageUpload && k.image == 9 && k.at.offset % 48 == 0);
    assert(storage + k.at.offset == m.data && r.busy == f.c.serial());
}

void test_image_views_and_resolve() {
    Fixture f;
    Resource r{};
    r.id = 7, r.width = r.height = 32, r.depth = r.samples = 1;
    r.dimension = kTexture2D, r.format = 39, r.layers = 3, r.mips = 4;
    ViewObject v{};
    ViewArgs a{{&r}, 40, kTexture2D, {1, 2, 3, 1}};
    create_view<ViewKind::Depth>(f.h, &a, {&v}, {});  // first layer beyond the array
    assert(reported == E_INVALIDARG && !f.head() && !v.id);
    reported = S_OK;
    a.v[2] = 1;
    create_view<ViewKind::Depth>(f.h, &a, {&v}, {});
    auto& k = *reinterpret_cast<const ViewCmd*>(shared.ring);
    assert(reported == S_OK && k.op == Op::CreateView && k.flags == 1 && k.mip == 2 && k.first == 1 && k.count == 1);
    constexpr u32 view_size = (sizeof(ViewCmd) + 7u) & ~7u;
    assert(k.size == view_size && f.head() == view_size);
    a.format = 41, a.v[0] = ~0u;
    ViewObject invalid{};
    create_view<ViewKind::Texture>(f.h, &a, {&invalid}, {});
    assert(reported == E_INVALIDARG && !invalid.id && f.head() == view_size);

    Resource dst = r, src = r;
    dst.id = 8, src.id = 9, dst.format = src.format = 28;
    src.samples = 4, src.mips = 1, src.width = src.height = 16;
    reported = S_OK;
    resolve(f.h, {&dst}, 4, {&src}, 2, 28);  // mismatched mip dimensions
    assert(reported == E_INVALIDARG && f.head() == view_size);
    reported = S_OK;
    resolve(f.h, {&dst}, 5, {&src}, 2, 28);
    auto& cmd = *reinterpret_cast<const CopyImageCmd*>(shared.ring + view_size);
    assert(reported == S_OK && cmd.op == Op::Resolve && cmd.to_mip == 1 && cmd.to_layer == 1 && cmd.from_layer == 2);
}

void test_view_reuse() {
    Fixture f;
    Resource r{};
    r.id = 2, r.buffer = true, r.bytes = 128, r.stride = 16;
    ViewArgs a{{&r}, 0, kBuffer, {4, 5, 2}};
    ViewObject v{};
    Handle view{&v};
    create_view<ViewKind::Uav>(f.h, &a, view, {});
    assert(reported == E_INVALIDARG && !f.head() && !arenas && !v.id);
    reported = S_OK;
    a.v[1] = 4;
    create_view<ViewKind::Uav>(f.h, &a, view, {});
    const u32 id = v.id;
    auto& first = *reinterpret_cast<const ViewCmd*>(shared.ring);
    assert(id && first.op == Op::CreateView && first.first == 4 && first.count == 4 && first.counter.arena);
    auto& bind = expect_once<UavsCmd>(f, Op::ComputeUavs, [&] { set_uavs(f.h, 3, 1, &view, nullptr); });
    assert(bind.uav[3] == id);
    const u32 at = f.head();
    destroy_view(f.h, view);
    auto& unbind = *reinterpret_cast<const UavsCmd*>(shared.ring + at);
    assert(unbind.op == Op::ComputeUavs && !unbind.uav[3] && unbind.counts[3] == ~0u);
    create_view<ViewKind::Uav>(f.h, &a, view, {});
    assert(reported == S_OK && v.id == id);
    auto& next = expect_once<UavsCmd>(f, Op::ComputeUavs, [&] { set_uavs(f.h, 6, 1, &view, nullptr); });
    assert(!next.uav[3] && next.uav[6] == id);
}

void test_binding_ranges() {
    Fixture f;
    Resource r{};
    r.id = 3, r.buffer = true, r.bytes = 512;
    Handle slots[] = {{&r}, {&r}};
    set_slots<Op::Textures, PS>(f.h, 127, 2, slots);
    set_slots<Op::Samplers, PS>(f.h, ~0u, 2, slots);
    dispatch_indirect(f.h, slots[0], 504);
    assert(reported == E_INVALIDARG && !f.head());
}

void test_constant_ranges() {
    Fixture f;
    Resource r{}, large{};
    r.id = 3, r.buffer = true, r.bytes = 768;
    large.id = 7, large.buffer = true, large.bytes = 0xffffff00u;
    Handle slots[] = {{&r}, {&large}, {&r}, {&large}, {&r}, {&r}, {&r}, {}};
    auto bind = [&](UINT n, const UINT* first, const UINT* count, u32 parts, UINT sent) {
        const u32 at = f.head();
        set_constants<VS>(f.h, 2, n, slots, first, count);
        const u32 size = (sizeof(BindCmd) + (1 + parts) * sent * sizeof(u32) + 7u) & ~7u;
        assert(reported == S_OK && f.head() == at + size);
        auto& k = *reinterpret_cast<const BindCmd*>(shared.ring + at);
        assert(k.op == Op::Constants && k.size == size && k.stage == VS && k.start == 2 && k.count == sent && k.parts == parts);
        set_constants<VS>(f.h, 2, n, slots, first, count);
        assert(reported == S_OK && f.head() == at + size);
        return reinterpret_cast<const u32*>(&k + 1);
    };

    // Limit by count, by the shader window and by the buffer end, even if the byte
    // count or the requested end would wrap at 32 bits. The last four slots unbind.
    const UINT first[] = {16, 8192, 32, 0x0fffffe0u, 48, 1u << 28, 16, 16};
    const UINT count[] = {16, 1u << 28, 32, 32, 16, 16, 0, 16};
    const u32 expected[3][8] = {
        {3, 7, 3, 7, 0, 0, 0, 0},
        {256, 131072, 512, 0xfffffe00u, 0, 0, 0, 0},
        {256, 65536, 256, 256, 0, 0, 0, 0},
    };
    auto* words = bind(8, first, count, 2, 8);
    assert(!memcmp(words, expected, sizeof expected));

    // Only the first length changed. Trim the two unchanged trailing slots.
    words = bind(3, first, nullptr, 2, 1);
    assert(words[0] == 3 && words[1] == 256 && words[2] == 512);
    words = bind(1, nullptr, count, 2, 1);
    assert(words[0] == 3 && !words[1] && words[2] == 256);
    words = bind(3, nullptr, nullptr, 0, 3);
    assert(words[0] == 3 && words[1] == 7 && words[2] == 3);
    // Odd counts have padding only after the last array.
    words = bind(3, first, nullptr, 2, 3);
    const u32 from_first[] = {3, 7, 3, 256, 131072, 512, 512, 65536, 256};
    assert(!memcmp(words, from_first, sizeof from_first));
    const u32 at = f.head();
    set_constants<VS>(f.h, 15, 2, slots, first, count);
    assert(reported == E_INVALIDARG && f.head() == at);
}

constexpr UINT kPassDraws = 192;

void draw_batch(Fixture& f, UINT count) {
    const u32 at = f.head(), submitted = hdr.submitted;
    for (UINT i = 0; i < count; ++i) draw(f.h, 3, 0);
    assert(f.head() == at + count * sizeof(DrawCmd) && hdr.submitted == submitted);
}

void change_targets(Handle h) {
    // Exercise a real boundary each time, including after the draw threshold.
    ViewObject view{};
    view.id = dev(h).bound.targets[0] == 1 ? 2 : 1;
    Handle color{&view};
    set_targets(h, &color, 1, 0, {}, nullptr, nullptr, 0, 0, 0, 0);
}

void test_pass_boundary() {
    Fixture f;
    hdr.sleeping = 1;
    // Do not publish manually while checking the driver's wake threshold.
    for (UINT i = 0; i < 31; ++i) draw(f.h, 3, 0);
    assert(hdr.sleeping);
    draw(f.h, 3, 0);
    assert(!hdr.sleeping && !hdr.submitted);
    draw_batch(f, kPassDraws - 33);
    change_targets(f.h);
    assert(!hdr.submitted);
    draw_batch(f, 1);
    const u32 at = f.head();
    change_targets(f.h);
    assert(hdr.submitted == 1 && f.head() == at + sizeof(FlushCmd) + sizeof(TargetsCmd));
    auto& submit = *reinterpret_cast<const FlushCmd*>(shared.ring + at);
    assert(submit.op == Op::Flush && submit.serial == 1);
    assert(reinterpret_cast<const TargetsCmd*>(shared.ring + at + sizeof(FlushCmd))->op == Op::Targets);
    change_targets(f.h);
    assert(hdr.submitted == 1);

    // A stalled reader permits at most two outstanding early submissions.
    draw_batch(f, kPassDraws);
    change_targets(f.h);
    assert(hdr.submitted == 2);
    for (int i = 0; i < 3; ++i) {
        draw_batch(f, kPassDraws);
        change_targets(f.h);
        assert(hdr.submitted == 2 && !waits && !probes);
    }
    hdr.completed = 1;
    change_targets(f.h);
    assert(hdr.submitted == 3);
}

void test_pass_flush_reset() {
    Fixture f;
    draw_batch(f, kPassDraws - 1);
    flush(f.h);
    assert(hdr.submitted == 1);
    draw_batch(f, 1);
    change_targets(f.h);
    assert(hdr.submitted == 1);
    draw_batch(f, kPassDraws - 1);
    change_targets(f.h);
    assert(hdr.submitted == 2);
}

void test_pass_loss() {
    Fixture f;
    draw_batch(f, kPassDraws);
    hdr.lost = 1;
    change_targets(f.h);
    assert(!hdr.submitted && !waits && !probes);
}

void dispatch_batch(Handle h, UINT count) {
    const u32 submitted = hdr.submitted;
    for (UINT i = 0; i < count; ++i) dispatch(h, 1, 1, 1);
    assert(hdr.submitted == submitted);
}

void test_compute_boundary() {
    Fixture f;
    dispatch_batch(f.h, 31);
    change_targets(f.h);
    assert(!hdr.submitted);
    dispatch_batch(f.h, 1);
    change_targets(f.h);
    assert(hdr.submitted == 1);

    dispatch_batch(f.h, 33);
    change_targets(f.h);
    assert(hdr.submitted == 1 && !waits && !probes);
    hdr.completed = 1;
    change_targets(f.h);
    assert(hdr.submitted == 2);
    hdr.completed = 2;
    change_targets(f.h);
    assert(hdr.submitted == 2);
}

void test_compute_flush_reset() {
    Fixture f;
    dispatch_batch(f.h, 31);
    flush(f.h);
    assert(hdr.submitted == 1);
    hdr.completed = 1;
    dispatch_batch(f.h, 31);
    change_targets(f.h);
    assert(hdr.submitted == 1);
    Resource args{1, true};
    args.bytes = 12;
    dispatch_indirect(f.h, {&args}, 0);
    assert(hdr.submitted == 1);
    change_targets(f.h);
    assert(hdr.submitted == 2);
}

void test_mixed_pass() {
    Fixture f;
    draw_batch(f, 1);
    dispatch_batch(f.h, 32);
    change_targets(f.h);
    assert(!hdr.submitted);
    draw_batch(f, kPassDraws - 2);
    change_targets(f.h);
    assert(!hdr.submitted);
    draw_batch(f, 1);
    change_targets(f.h);
    assert(hdr.submitted == 1);
}

void test_compute_loss() {
    Fixture f;
    dispatch_batch(f.h, 32);
    hdr.lost = 1;
    change_targets(f.h);
    assert(!hdr.submitted && !waits && !probes);
}

void test_disjoint_completion() {
    Fixture f;
    hdr.timestamp_frequency = 1000000;
    Query interval{}, stamp{};
    interval.kind = QDisjoint, stamp.kind = QTimestamp;
    begin_query(f.h, {&interval});
    end_query(f.h, {&stamp});
    end_query(f.h, {&interval});
    u64 result[2] = {13, 17};
    query_data(f.h, {&interval}, result, sizeof result, 1);
    assert(reported == kStillDrawing && !hdr.submitted && result[0] == 13);
    reported = S_OK;
    query_data(f.h, {&interval}, nullptr, 0, 0);
    assert(reported == kStillDrawing && hdr.submitted == stamp.serial && !waits);
    hdr.completed = hdr.submitted;
    reported = S_OK;
    query_data(f.h, {&interval}, result, sizeof result, 1);
    assert(reported == S_OK && result[0] == hdr.timestamp_frequency && result[1] == 0 && !waits);
}

void test_query_poll(bool no_flush) {
    Fixture f;
    Query q{};
    q.kind = QEvent;
    end_query(f.h, {&q});
    // The first probe times out. The reader then exits without writing lost.
    for (int i = 0; i < 128; ++i) {
        if (i == 64) disconnected = true;
        reported = S_OK;
        query_data(f.h, {&q}, nullptr, 0, no_flush);
        assert(reported == (i == 127 ? kDeviceRemoved : kStillDrawing));
    }
    assert(probes == 2 && !waits && hdr.submitted == (no_flush ? 0u : 1u));
}

void test_staging_poll(bool busy_only) {
    Fixture f;
    Resource r{};
    r.staging = true;
    r.mips = r.layers = 1;
    r.busy = f.c.serial();
    disconnected = true;
    for (int i = 0; i < 64; ++i) {
        if (busy_only) {
            assert(bool(staging_busy(f.h, {&r})) == (i < 63));
        } else {
            Mapped m{storage, 1, 1};
            reported = S_OK;
            map(f.h, {&r}, 0, 1, 0x100000, &m);
            assert(!m.data && reported == (i < 63 ? kStillDrawing : kDeviceRemoved));
        }
    }
    assert(probes == 1 && !waits && hdr.submitted == (busy_only ? 0u : 1u));
}

void test_failed_query() {
    Fixture f;
    Query q{};
    q.id = 7;
    q.kind = QOcclusion;
    begin_query(f.h, {&q});
    deny_memory = true;
    const u32 before = f.head();
    end_query(f.h, {&q});
    assert(reported == E_OUTOFMEMORY && !q.ended && !q.result);
    auto* cancel = reinterpret_cast<ObjectCmd*>(shared.ring + before);
    assert(cancel->op == Op::DestroyQuery && cancel->id == q.id);
    u64 result = 123;
    reported = S_OK;
    query_data(f.h, {&q}, &result, sizeof result, 1);
    assert(reported == E_OUTOFMEMORY && result == 123);
    reported = S_OK;
    query_data(f.h, {&q}, nullptr, 0, 0);
    assert(reported == E_OUTOFMEMORY && !hdr.submitted);

    deny_memory = false;
    reported = S_OK;
    begin_query(f.h, {&q});
    end_query(f.h, {&q});
    assert(q.result && q.ended && reported == S_OK);
    reinterpret_cast<QueryResult*>(f.c.at(q.result))->value[0] = 42;
    hdr.completed = f.c.flush();
    query_data(f.h, {&q}, &result, sizeof result, 1);
    assert(reported == S_OK && result == 42);

    hdr.lost = 1;
    const u32 head = f.head();
    end_query(f.h, {&q});
    assert(reported == kDeviceRemoved && f.head() == head);
}

void test_pressure_loss(bool present_frame) {
    Fixture f;
    Resource image{};
    image.width = image.height = 32;
    image.depth = image.mips = image.layers = 1;
    image.format = 28;
    if (present_frame) {
        f.c.give(f.c.take(257u << 20, Upload));
        disconnected = true;
        assert(prepare_surface(f.d, image, 0) == kDeviceRemoved && !image.surface);
    } else {
        for (int i = 0; i < 3; ++i) f.c.give_texels(f.c.take_texels(32u << 20));
        disconnected = true;
        update(f.h, {&image}, 0, nullptr, storage, 128, sizeof storage);
        assert(reported == kDeviceRemoved);
    }
    assert(waits == 1 && hdr.lost);
    Resource buffer{};
    buffer.buffer = true;
    buffer.bytes = 32;
    Mapped m{storage, 1, 1};
    reported = S_OK;
    map(f.h, {&buffer}, 0, 4, 0, &m);
    assert(reported == kDeviceRemoved && !m.data);
}
}  // namespace

extern "C" long NtDisplayString(void*) { return 0; }
void* GetProcAddress(HANDLE, const char*) { return reinterpret_cast<void*>(fake_escape); }
void Sleep(UINT) { assert(false); }

int main() {
    test_pipeline_bindings();
    test_viewport_and_scissor();
    test_binding_contexts();
    test_binding_loss();
    test_repeated_counter_reset();
    test_transfer_ranges();
    test_bc_copy();
    test_bc_staging_copy();
    test_planar_support();
    test_planar_layout();
    test_mapped_texture();
    test_image_views_and_resolve();
    test_view_reuse();
    test_binding_ranges();
    test_constant_ranges();
    test_disjoint_completion();
    test_pass_boundary();
    test_pass_flush_reset();
    test_pass_loss();
    test_compute_boundary();
    test_compute_flush_reset();
    test_mixed_pass();
    test_compute_loss();
    for (bool flag : {false, true}) {
        test_query_poll(flag);
        test_staging_poll(flag);
        test_pressure_loss(flag);
    }
    test_failed_query();
}
