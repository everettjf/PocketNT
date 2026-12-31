// Run from driver/umd with c++ -std=c++17 -Itests tests/bindings_test.cpp -o bindings_test && ./bindings_test
#include "../client.cpp"
#include "../main.cpp"

namespace {
struct Shared {
    Header h;
    u8 gap[kHeader - sizeof(Header)];
    u8 ring[kRingSize];
} shared;
static_assert(offsetof(Shared, ring) == kHeader);
Header& hdr = shared.h;
HRESULT reported;

LONG fake_escape(const KmtEscape* k) {
    auto& e = *static_cast<Escape*>(k->data);
    assert(e.op == Escape::Connect);
    e.p = uintptr_t(&shared);
    return 0;
}
void on_error(Handle, HRESULT e) { reported = e; }

struct Fixture {
    Client c = *Client::get();
    void* callbacks[1] = {fn(on_error)};
    Device d{};
    Handle h{&d};
    Fixture() {
        hdr = {};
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

// Check the complete packet size, including padding, and reject any extra commands.
template <typename T, typename F>
const T& packet(Fixture& f, Op op, u32 extra, F send) {
    const u32 at = f.head(), bytes = (sizeof(T) + extra + 7) & ~7u;
    send();
    assert(reported == S_OK && f.head() == at + bytes);
    auto& k = *reinterpret_cast<const T*>(shared.ring + at);
    assert(k.op == op && k.size == bytes);
    return k;
}

template <typename T, typename F>
const T& once(Fixture& f, Op op, u32 extra, F bind) {
    auto& k = packet<T>(f, op, extra, bind);
    const u32 at = f.head();
    bind();
    assert(reported == S_OK && f.head() == at);
    return k;
}

void test_vertex_ranges() {
    Fixture f;
    Resource a{}, b{};
    a.id = 3, b.id = 7;
    a.written = {1, 256, 256, Upload};
    Handle buffers[] = {{&a}, {&b}, {}, {&a}, {&b}};
    UINT strides[] = {16, 8, 0, 16, 8}, offsets[] = {4, 32, 0, 8, 64};
    auto bind = [&] { set_vertex_buffers(f.h, 0, 5, buffers, strides, offsets); };
    auto& all = once<VertexBuffersCmd>(f, Op::VertexBuffers, 5 * sizeof(VertexBuffer), bind);
    assert(!all.start && all.count == 5);
    strides[1] = 12;
    offsets[3] = 24;
    auto& mid = once<VertexBuffersCmd>(f, Op::VertexBuffers, 3 * sizeof(VertexBuffer), bind);
    auto* v = reinterpret_cast<const VertexBuffer*>(&mid + 1);
    assert(mid.start == 1 && mid.count == 3);
    assert(v[0].buffer == b.id && v[0].stride == 12 && v[0].offset == 32);
    assert(!v[1].buffer && v[2].buffer == a.id && v[2].offset == 24);
    auto& k = packet<CopyCountCmd>(f, Op::DrawAuto, 0, [&] { draw_auto(f.h); });
    assert(k.counter.offset == a.written.offset && k.offset == 16 && k.to == 4);
    buffers[2] = {&b};
    auto& sub = once<VertexBuffersCmd>(f, Op::VertexBuffers, sizeof(VertexBuffer), [&] {
        set_vertex_buffers(f.h, 1, 3, buffers + 1, strides + 1, offsets + 1);
    });
    assert(sub.start == 2 && sub.count == 1);
    const u32 at = f.head();
    bind();
    assert(f.head() == at);
    buffers[0] = {};
    once<VertexBuffersCmd>(f, Op::VertexBuffers, sizeof(VertexBuffer), bind);
    assert(!f.d.vertices);
}

template <Op O, UINT Limit, typename Object>
void test_stage_ranges() {
    Fixture f;
    Object a{}, b{};
    a.id = 1, b.id = 2;
    Handle slots[5]{};
    constexpr UINT start = Limit - 5;
    auto bind = [&] { set_slots<O, PS>(f.h, start, 5, slots); };
    auto& empty = once<BindCmd>(f, O, 20, bind);
    assert(empty.stage == PS && empty.start == start && empty.count == 5 && !empty.parts);
    slots[1] = {&a}, slots[3] = {&b};
    auto& mid = once<BindCmd>(f, O, 12, bind);
    auto* ids = reinterpret_cast<const u32*>(&mid + 1);
    assert(mid.start == start + 1 && mid.count == 3 && ids[0] == 1 && !ids[1] && ids[2] == 2);
    auto& cs = once<BindCmd>(f, O, 20, [&] { set_slots<O, CS>(f.h, start, 5, slots); });
    assert(cs.stage == CS && cs.start == start && cs.count == 5);
    slots[3] = {};
    auto& clear = once<BindCmd>(f, O, 4, [&] { set_slots<O, PS>(f.h, start + 2, 3, slots + 2); });
    assert(clear.start == start + 3 && clear.count == 1 && !*reinterpret_cast<const u32*>(&clear + 1));
    const u32 at = f.head();
    bind();
    assert(f.head() == at);
    set_slots<O, PS>(f.h, start + 1, 5, slots);
    assert(reported == E_INVALIDARG && f.head() == at);
}

void test_slot_tables() {
    Fixture f;
    Numbered sampler{1};
    ViewObject view{};
    view.id = 1;
    Resource buffer{};
    buffer.id = 1;
    Handle s{&sampler}, t{&view}, c{&buffer};
    once<BindCmd>(f, Op::Textures, 4, [&] { set_slots<Op::Textures, VS>(f.h, 2, 1, &t); });
    once<BindCmd>(f, Op::Samplers, 4, [&] { set_slots<Op::Samplers, VS>(f.h, 2, 1, &s); });
    once<BindCmd>(f, Op::Constants, 4, [&] { set_constants0<VS>(f.h, 2, 1, &c); });
}

void test_index_and_buffer_reuse() {
    Fixture f;
    Resource r{};
    r.id = f.c.new_id(Buffers), r.buffer = true;
    Handle h{};
    UINT format = 0, offset = 0;
    auto index = [&] { set_index_buffer(f.h, h, format, offset); };
    once<IndexBufferCmd>(f, Op::IndexBuffer, 0, index);
    h = {&r}, format = 57;
    once<IndexBufferCmd>(f, Op::IndexBuffer, 0, index);
    format = 42;
    auto& changed = once<IndexBufferCmd>(f, Op::IndexBuffer, 0, index);
    assert(changed.buffer == r.id && changed.format == 42 && !changed.offset);
    offset = 8;
    auto& moved = once<IndexBufferCmd>(f, Op::IndexBuffer, 0, index);
    assert(moved.offset == 8);
    UINT stride = 24;
    auto vertex = [&] { set_vertex_buffers(f.h, 31, 1, &h, &stride, &offset); };
    once<VertexBuffersCmd>(f, Op::VertexBuffers, sizeof(VertexBuffer), vertex);
    auto constant = [&] { set_constants0<VS>(f.h, 15, 1, &h); };
    once<BindCmd>(f, Op::Constants, 4, constant);
    const u32 id = r.id;
    destroy_resource(f.h, h);
    r.id = f.c.new_id(Buffers);
    assert(r.id == id);
    once<BindCmd>(f, Op::Constants, 4, constant);
    once<VertexBuffersCmd>(f, Op::VertexBuffers, sizeof(VertexBuffer), vertex);
    once<IndexBufferCmd>(f, Op::IndexBuffer, 0, index);
    h = {};
    once<IndexBufferCmd>(f, Op::IndexBuffer, 0, index);
}

void test_view_and_sampler_reuse() {
    Fixture f;
    ViewObject v{};
    Numbered s{};
    Handle t{&v}, sampler{&s};
    for (int pass = 0; pass < 2; ++pass) {
        v.id = f.c.new_id(Views), s.id = f.c.new_id(Samplers);
        assert(v.id == 1 && s.id == 1);
        once<BindCmd>(f, Op::Textures, 4, [&] { set_slots<Op::Textures, PS>(f.h, 2, 1, &t); });
        once<BindCmd>(f, Op::Textures, 4, [&] { set_slots<Op::Textures, CS>(f.h, 127, 1, &t); });
        once<BindCmd>(f, Op::Samplers, 4, [&] { set_slots<Op::Samplers, CS>(f.h, 15, 1, &sampler); });
        destroy_view(f.h, t);
        destroy_small<Samplers, Op::DestroySampler>(f.h, sampler);
    }
}

void test_target_pass_boundaries() {
    Fixture f;
    ViewObject a{}, b{}, z{};
    a.id = f.c.new_id(Views), b.id = f.c.new_id(Views), z.id = f.c.new_id(Views);
    a.kind = b.kind = ViewKind::Target, z.kind = ViewKind::Depth;
    Handle color{&a}, depth{&z};
    const UINT count = 7;
    auto bind = [&](const Handle* uav = nullptr) {
        const UINT n = uav ? 1 : 0;
        set_targets(f.h, &color, 1, 0, depth, uav, uav ? &count : nullptr, 1, n, 1, n);
    };
    auto draw_pass = [&] {
        hdr.completed = hdr.submitted;  // Keep the early submission limit out of the test.
        for (UINT i = 0; i < 192; ++i) draw(f.h, 3, 0);
        assert(hdr.submitted == hdr.completed);
    };
    auto expect_boundary = [&](const Handle* uav = nullptr) {
        const u32 at = f.head(), serial = f.c.serial();
        bind(uav);
        assert(reported == S_OK && hdr.submitted == serial);
        assert(f.head() == at + sizeof(FlushCmd) + sizeof(TargetsCmd));
        auto& submit = *reinterpret_cast<const FlushCmd*>(shared.ring + at);
        assert(submit.op == Op::Flush && submit.size == sizeof submit && submit.serial == serial);
        auto& k = *reinterpret_cast<const TargetsCmd*>(shared.ring + at + sizeof submit);
        assert(k.op == Op::Targets && k.size == sizeof k);
        assert(k.target[0] == id_of(color) && k.depth == id_of(depth));
        assert(k.uav_count == (uav ? 1u : 0u));
        if (uav) assert(k.uav_start == 1 && k.uav[0] == id_of(*uav) && k.counts[0] == count);
    };

    packet<TargetsCmd>(f, Op::Targets, 0, bind);
    draw_pass();
    // Repeating a plain target bind neither emits a packet nor ends the pass.
    const u32 at = f.head();
    bind();
    assert(reported == S_OK && f.head() == at && !hdr.submitted);
    color = {&b};
    expect_boundary();

    // Reusing either bound view's ID must invalidate the previous attachment set.
    for (auto* view : {&b, &z}) {
        const u32 id = view->id;
        destroy_view(f.h, {view});
        view->id = f.c.new_id(Views);
        assert(view->id == id);
        draw_pass();
        expect_boundary();
    }
    draw_pass();
    depth = {};
    expect_boundary();

    Resource storage{};
    ViewObject output{f.c.new_id(Views), ViewKind::Uav, &storage, {}};
    Handle uav{&output};
    draw_pass();
    expect_boundary(&uav);
    draw_pass();
    expect_boundary(&uav);  // Even an identical counter reset is significant.
    draw_pass();
    expect_boundary();  // Dropping the UAV also ends the pass.
}

void test_move_buffer() {
    Fixture f;
    Resource r{};
    r.buffer = true, r.id = 5, r.bind = 0x0B, r.bytes = 256;
    r.memory = {1, 256, 256, Upload};
    ViewObject v{3, ViewKind::Texture, &r, {}};
    Handle buffer{&r}, view{&v};
    UINT stride = 16, offset = 4;
    auto bind = [&] {
        set_vertex_buffers(f.h, 0, 1, &buffer, &stride, &offset);
        set_index_buffer(f.h, buffer, 42, offset);
        set_slots<Op::Textures, VS>(f.h, 0, 1, &view);
    };
    bind();
    draw_indexed(f.h, 3, 0, 0);
    for (Place at : {Place{1, 512}, Place{2, 512}}) {
        r.memory = {at.arena, at.offset, 256, Upload};
        auto& move = packet<BufferCmd>(f, Op::MoveBuffer, 0, [&] {
            Use u(f.h);
            move_buffer(u, r);
        });
        assert(move.id == r.id && move.size_bytes == r.bytes && move.at.arena == at.arena && move.at.offset == at.offset);
        packet<DrawCmd>(f, Op::DrawIndexed, 0, [&] {
            bind();
            draw_indexed(f.h, 3, 0, 0);
        });
    }
}

void test_context_and_flush() {
    Fixture f;
    Device other{};
    other.client = &f.c;
    f.d.context = 1, other.context = 2;
    auto bind = [](Handle h) { set_index_buffer(h, {}, 0, 0); };
    bind(f.h);
    flush(f.h);
    const u32 at = f.head();
    bind(f.h);
    assert(f.head() == at);
    bind({&other});
    assert(f.head() == at + sizeof(ContextCmd) + sizeof(IndexBufferCmd));
    auto& back = packet<ContextCmd>(f, Op::Context, 0, [&] { bind(f.h); });
    assert(back.id == f.d.context && !back.end);
}

void test_binding_loss() {
    Fixture f;
    Handle empty{};
    UINT zero = 0;
    auto check = [&](auto bind) {
        bind();
        const u32 at = f.head();
        hdr.lost = 1;
        bind();
        assert(reported == kDeviceRemoved && f.head() == at);
        reported = S_OK;
        hdr.lost = 0;
    };
    check([&] { set_vertex_buffers(f.h, 0, 1, &empty, &zero, &zero); });
    check([&] { set_index_buffer(f.h, {}, 0, 0); });
    check([&] { set_constants0<GS>(f.h, 0, 1, &empty); });
    check([&] { set_slots<Op::Textures, GS>(f.h, 0, 1, &empty); });
    check([&] { set_slots<Op::Samplers, GS>(f.h, 0, 1, &empty); });
    const u32 at = f.head();
    set_vertex_buffers(f.h, 32, 1, &empty, &zero, &zero);
    assert(reported == E_INVALIDARG && f.head() == at);
}
}  // namespace

extern "C" long NtDisplayString(void*) { return 0; }
void* GetProcAddress(HANDLE, const char*) { return reinterpret_cast<void*>(fake_escape); }
void Sleep(UINT) { assert(false); }

int main() {
    test_binding_loss();
    test_move_buffer();
    test_context_and_flush();
    test_index_and_buffer_reuse();
    test_view_and_sampler_reuse();
    test_target_pass_boundaries();
    test_stage_ranges<Op::Textures, 128, ViewObject>();
    test_stage_ranges<Op::Samplers, 16, Numbered>();
    test_slot_tables();
    test_vertex_ranges();
}
