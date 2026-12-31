// From driver/umd: c++ -std=c++17 -O2 -Itests tests/client_test.cpp -o client_test && ./client_test
#include "../client.cpp"
#include "../main.cpp"

namespace {
struct Shared {
    Header h;
    u8 gap[kHeader - sizeof(Header)];
    u8 ring[kRingSize];
};
static_assert(offsetof(Shared, ring) == kHeader);
Shared shared;
Header& hdr = shared.h;
u32 arenas, waits, wakes, sleeps, polls;
u64 arena_bytes;
bool reject_extra_tail;
u32 rejected;
constexpr u32 MiB = 1u << 20;
alignas(256) u8 storage[65536];  // The large allocations below need IDs only.

enum FrameEvent { Shown, Pace, Arm, Drain, Wait, Callback, Retire, Deallocate };
struct FrameKernel {
    bool reject_arm, reject_drain, reject_shown, defer_unarmed, reject_allocation;
    HRESULT callback_result;
    UINT allocations, pending, released, opened, original, from, to;
    u32 serial, queued, wait_head, shown_head, remaining, pace;
    SharedTexture texture;
    std::vector<FrameEvent> events;

    void expect(std::initializer_list<FrameEvent> order) {
        assert(events == std::vector<FrameEvent>(order));
        events.clear();
    }
} frames;

struct CoreLayer {
    Handle device;
    Resource* deferred;
} core;

LONG fake_escape(const KmtEscape* k) {
    auto& e = *static_cast<Escape*>(k->data);
    switch (e.op) {
    case Escape::Connect: e.p = uintptr_t(&shared); e.b = 1; break;
    case Escape::AddArena:
        if (reject_extra_tail && e.p == 64 * MiB + kArenaTail) {
            ++rejected;
            return -1;
        }
        arena_bytes += e.p;
        e.b = ++arenas;
        e.p = uintptr_t(storage);
        break;
    case Escape::Wake: ++wakes; hdr.tail = hdr.head; break;
    case Escape::Shown:
        if (e.a == ~0u || e.a == 2000000 || !e.a) {
            frames.events.push_back(Shown);
            frames.shown_head = hdr.head;
            if (frames.reject_shown) return -1;
            if (!frames.queued) e.b = 1;
            else if (frames.remaining <= e.a) {
                clock_us += frames.remaining;
                hdr.completed = frames.queued;
                frames.queued = 0;
            }
        } else {
            frames.events.push_back(Pace);
            frames.pace = e.a;
            clock_us += e.a;
        }
        break;
    case Escape::Known:
        assert(e.a && e.a == frames.original);
        e.b = 0;  // No other handles keep the shared image alive.
        break;
    case Escape::ArmFrame:
        assert(!frames.pending && e.a && e.b == hdr.submitted && e.b != hdr.completed);
        frames.events.push_back(Arm);
        if (frames.reject_arm) return -1;  // kernel with only upstream Shown
        frames.pending = e.a;
        frames.serial = e.b;
        break;
    case Escape::DrainFrame:
        assert(frames.pending && e.a == frames.pending);
        frames.events.push_back(Drain);
        if (frames.reject_drain) return -1;
        frames.pending = 0;
        if (frames.queued) {
            assert(frames.queued == frames.serial);
            hdr.completed = frames.queued;
            frames.queued = 0;
        }
        break;
    case Escape::Wait:
        hdr.sleeping = 0;
        if (!e.b) {
            assert(e.a == hdr.submitted + 1);
            assert(e.p == sizeof(FlushCmd) && hdr.head - hdr.tail == kRingSize);
            if (++polls == 1) return 0x102;  // timeout alone does not mean lost
            hdr.lost = 1;
            return -1;
        }
        if (frames.allocations) {
            assert(!frames.pending);
            if (e.a == frames.serial) frames.wait_head = hdr.head;
            frames.events.push_back(Wait);
        }
        ++waits;
        assert(int(e.a - hdr.completed) > 0 && int(hdr.submitted - e.a) >= 0);
        hdr.completed = e.a;
        break;
    default: assert(false);
    }
    return 0;
}

void test_wrap(Client& c) {
    // Head is eight bytes short of wrapping both the ring and the 32-bit byte counter.
    // An empty ring can fit the payload only after the reader has consumed the pad.
    hdr.sleeping = 1;
    auto* cmd = c.command<Command>(Op::Pad, kRingSize - sizeof(Command));
    auto* pad = reinterpret_cast<Command*>(shared.ring + kRingSize - 8);
    assert(pad->op == Op::Pad && pad->size == 8);
    assert(hdr.head == 0 && hdr.tail == 0 && cmd->size == kRingSize);
    c.push();
    assert(hdr.head == kRingSize);
    hdr.tail = hdr.head;
    assert(!c.command<ShaderCmd>(Op::CreateShader, kRingSize));
    assert(!c.command<ShaderCmd>(Op::CreateShader, 1ull << 32));
    assert(!c.reserve(0) && !c.reserve(9) && !c.reserve(kRingSize + 8));
}

void test_publication(Client c) {
    const Header old = hdr;
    const u32 before = wakes;
    hdr.sleeping = 1;
    for (u32 i = 0; i < 1024 / sizeof(Command); ++i) {
        assert(hdr.head == old.head && hdr.sleeping);
        c.command<Command>(Op::Pad);
        c.push();
    }
    assert(hdr.head == old.head + 1024 && hdr.tail == hdr.head && wakes == before + 1);
    assert(hdr.submitted == old.submitted && !hdr.sleeping);

    // An explicit wake also publishes a partial batch to an active reader.
    c.command<Command>(Op::Pad);
    c.push();
    assert(hdr.head == old.head + 1024);
    c.wake();
    assert(hdr.head == old.head + 1024 + sizeof(Command) && wakes == before + 1);
    hdr = old;
}

void test_wait_wakes(Client c) {
    const Header old = hdr;
    const u32 before = wakes;
    // Crossing the publication threshold with Flush must still leave the wake to Wait.
    hdr.sleeping = 1;
    c.command<Command>(Op::Pad, 1024 - sizeof(FlushCmd) - sizeof(Command));
    c.push();
    assert(c.wait(c.serial()));
    assert(hdr.head == old.head + 1024 && !hdr.sleeping && wakes == before && waits == 1 && hdr.completed == hdr.submitted);

    // Waiting for an older submission publishes pending work without submitting it.
    const u32 serial = c.flush(false), at = hdr.head;
    hdr.sleeping = 1;
    c.command<Command>(Op::Pad);
    c.push();
    assert(hdr.head == at && c.wait(serial));
    assert(hdr.head == at + sizeof(Command) && hdr.submitted == serial && hdr.completed == serial);
    assert(wakes == before && waits == 2);

    // A completed submission needs neither publication nor a wake. The next
    // explicit wake must still publish the pending commands.
    hdr.sleeping = 1;
    const u32 completed_at = hdr.head;
    c.command<Command>(Op::Pad);
    c.push();
    assert(c.wait(serial) && hdr.head == completed_at && hdr.sleeping);
    assert(wakes == before && waits == 2);
    c.wake();
    assert(hdr.head == completed_at + sizeof(Command) && wakes == before + 1);
    hdr = old;
    waits = 0;
}

void test_reclaim_wrap(Client c) {
    // Move both cursors off zero, then grow the wrapped queue with two live submissions.
    c.give(c.take(256, Upload));
    hdr.completed = c.flush();
    const Slice first = c.take(256, Upload);
    assert(first && !first.offset);
    c.give(first);
    const u32 older = c.flush();
    constexpr u32 count = 8192;
    for (u32 i = 1; i <= count; ++i) {
        const Slice s = c.take(256, Upload);
        assert(s.arena == first.arena && s.offset == i * 256);
        c.give(s);
    }
    hdr.completed = older;
    const Slice recycled = c.take(256, Upload);
    assert(recycled.arena == first.arena && recycled.offset == first.offset);
    const Slice fresh = c.take(256, Upload);
    assert(fresh.arena == first.arena && fresh.offset == (count + 1) * 256);
    hdr.completed = c.flush();
    for (u32 i = count; i; --i) {
        const Slice s = c.take(256, Upload);
        assert(s.arena == first.arena && s.offset == i * 256);
    }
    assert(arenas == 1 && !waits);
}

void test_reclaim(Client& c) {
    Slice first = c.take(32u << 20, Upload);
    Slice pending = c.take(257u << 20, Upload);
    c.give(first);
    hdr.completed = c.flush();
    c.give(pending);
    // The completed slice fits after reclaim. Even under pressure, don't wait for the next one.
    Slice again = c.take(first.size, Upload);
    assert(again.arena == first.arena && again.offset == first.offset);
    assert(!waits && hdr.submitted == 1 && arenas == 2);
    Slice big = c.take(pending.size, Upload);
    assert(waits == 1 && hdr.submitted == 2 && big.arena == pending.arena);
}

HRESULT error;
void on_error(Handle, HRESULT e) { error = e; }

void test_texture_batch(Client c) {
    c.give(c.take(32 * MiB, Upload));
    c.give(c.take(32 * MiB, Readback));
    c.give_texels(c.take_texels(8 * MiB));
    assert(!hdr.submitted);
    hdr.completed = c.flush();  // a partial batch must not count towards the next one
    c.give_texels(c.take_texels(32 * MiB - sizeof storage));
    assert(hdr.submitted == 1 && !waits);

    // Cross the boundary through the DDI. The transfer must precede its flush.
    Device d{};
    void* callbacks[] = {fn(on_error)};
    d.client = &c, d.callbacks = callbacks;
    Resource r{};
    r.id = 7, r.format = 28, r.width = r.height = 128, r.mips = r.depth = r.layers = 1;
    static u8 pixels[sizeof storage];
    pixels[0] = 9, pixels[sizeof pixels - 1] = 5;
    const u32 start = hdr.head;
    update({&d}, {&r}, 0, nullptr, pixels, 512, sizeof pixels);
    auto* copy = reinterpret_cast<TransferCmd*>(shared.ring + start % kRingSize);
    auto* end = reinterpret_cast<FlushCmd*>(copy + 1);
    assert(copy->op == Op::ImageUpload && copy->image == r.id && !copy->at.offset);
    assert(copy->row_pitch == 512 && copy->slice_pitch == sizeof pixels);
    assert(!memcmp(storage, pixels, sizeof pixels));
    assert(end->op == Op::Flush && end->serial == 2 && hdr.submitted == 2 && !waits);
    assert(hdr.head - start == sizeof(TransferCmd) + sizeof(FlushCmd));
}

void test_texture_stream(Client c, u32 size, bool fast) {
    // Only the IDs and offsets are used. A slow reader advances solely on Wait.
    u32 owners[3][16]{};
    const u32 count = 512 * MiB / size;
    const u32 limit = fast ? 1 : size <= 32 * MiB ? 2 : 3;
    for (u32 i = 0; i < count; ++i) {
        Slice s = c.take_texels(size);
        assert(s && s.arena <= limit && s.size == size && s.offset % size == 0 && s.offset + size <= 64 * MiB);
        if (i < limit * (64 * MiB / size)) assert(!waits);  // use the available space first
        u32& owner = owners[s.arena - 1][s.offset / size];
        assert(owner <= hdr.completed);  // never overwrite a live upload
        owner = c.serial();
        c.give_texels(s);
        if (fast) hdr.completed = hdr.submitted;
    }
    const u32 batches = size > 32 * MiB ? count : 16;
    assert(hdr.submitted == batches && waits <= (fast ? 0 : batches / 2));
    assert(arenas <= limit && arena_bytes == arenas * (64 * MiB + kArenaTail));
    printf("%u x %u MiB (%s): %u arenas, %llu KiB, %u flushes, %u waits\n", count, size / MiB,
           fast ? "prompt" : "stalled", arenas, static_cast<unsigned long long>(arena_bytes >> 10), hdr.submitted, waits);

    if (size == 32 * MiB) {
        // Adjacent retired slices must still coalesce for a larger request.
        hdr.completed = hdr.submitted;
        u32 before = arenas, blocked = waits;
        Slice whole = c.take_texels(64 * MiB);
        assert(whole && !whole.offset && arenas == before && waits == blocked);
    }
}

void test_split_reuse(Client c) {
    Slice pending = c.take_texels(4 * MiB);
    Slice donor = c.take_texels(4 * MiB);
    for (u32 i = 2; i < 16; ++i) c.take_texels(4 * MiB);  // exhaust the bump range
    Slice pressure = c.take(257 * MiB, Readback);
    c.give(donor);
    hdr.completed = c.flush();
    c.give(pending);
    c.give(pressure);

    // All four slices stay live. They must cover the retired block exactly,
    // without growing the arena pool or waiting for the adjacent upload.
    for (u32 i = 0; i < 4; ++i) {
        Slice s = c.take_texels(MiB - 1);
        assert(s && s.kind == Upload && s.arena == donor.arena);
        assert(s.size == MiB && s.offset == donor.offset + i * MiB);
    }
    assert(arenas == 2 && !waits && hdr.submitted == 1);

    // The existing pressure wait retires another splittable block.
    Slice next = c.take(2 * MiB, Upload);
    assert(waits == 1 && arenas == 2 && hdr.completed == 2);
    assert(next && next.arena == pending.arena && next.offset == pending.offset && next.size == 2 * MiB);
}

void test_split_limits(Client c) {
    Slice large = c.take(4 * MiB, Readback);
    for (u32 i = 1; i < 15; ++i) c.take(4 * MiB, Readback);
    Slice medium = c.take(2 * MiB, Readback);
    c.give(large);
    c.give(medium);
    hdr.completed = c.flush();

    Slice bump = c.take(MiB, Readback);
    assert(bump.arena == large.arena && bump.offset == 62 * MiB);
    Slice upload = c.take_texels(MiB);
    assert(upload && upload.kind == Upload && upload.arena != large.arena);
    for (u32 i = 0; i < 2; ++i) {
        Slice s = c.take(MiB, Readback);
        assert(s && s.kind == Readback && s.arena == medium.arena);
        assert(s.size == MiB && s.offset == medium.offset + i * MiB);
    }
    // Splitting leaves the short bump tail available for smaller requests.
    for (u32 size = MiB / 2; size >= kArenaTail; size /= 2) {
        Slice s = c.take(size, Readback);
        assert(s.arena == large.arena && s.offset == 64 * MiB - 2 * size);
    }
    assert(arenas == 2);
    Slice tiny = c.take(256, Readback);
    assert(tiny && tiny.arena != large.arena && arenas == 3);
    Slice intact = c.take(4 * MiB, Readback);
    assert(intact.arena == large.arena && intact.offset == large.offset && !waits);
}

void test_arena_fallback(Client c) {
    reject_extra_tail = true;
    Slice first = c.take_texels(32 * MiB);
    Slice second = c.take_texels(32 * MiB);
    assert(first && second && first.arena != second.arena);
    assert(!c.take_texels(64 * MiB));  // the tail would overlap the slice
    assert(rejected == 3 && arenas == 2 && arena_bytes == 128 * MiB);
    for (u32 i = 0; i < 16; ++i) {
        Slice s = c.take_texels(4 * MiB);
        assert(s && s.offset + s.size <= 64 * MiB - kArenaTail);
    }
    assert(rejected == 5 && arenas == 4 && arena_bytes == 256 * MiB);
    reject_extra_tail = false;
}

void test_lost_allocations(Client c) {
    c.give(c.take(256, Upload));
    hdr.completed = c.flush();
    c.give(c.take(8 * MiB, Upload));  // reclaim the small slot, leave a large free range
    c.flush();
    hdr.lost = 1;
    hdr.completed = hdr.submitted;
    assert(!c.take(256, Upload) && !c.take(512, Upload));
    assert(!c.take_texels(8 * MiB) && !c.take_texels(64 * MiB));
    assert(arenas == 2 && !waits);
}

void test_textures(const Client& empty) {
    const Header initial = hdr;
    auto reset = [&] {
        hdr = initial;
        arenas = waits = 0;
        arena_bytes = 0;
    };
    test_reclaim_wrap(empty);
    reset();
    test_arena_fallback(empty);
    reset();
    test_split_reuse(empty);
    reset();
    test_split_limits(empty);
    reset();
    test_lost_allocations(empty);
    reset();
    test_texture_batch(empty);
    reset();
    for (u32 size : {4 * MiB, 16 * MiB, 32 * MiB, 64 * MiB}) {
        test_texture_stream(empty, size, true);
        reset();
        test_texture_stream(empty, size, false);
        reset();
    }
}

HRESULT on_create_context(HANDLE device, void*) {
    assert(!static_cast<Client*>(device)->lock);
    return S_OK;
}

void on_process(Handle h) {
    assert(h.p == &core && !dev(core.device).client->lock);
    frames.events.push_back(Retire);
    if (Resource* r = core.deferred) {
        core.deferred = nullptr;  // A recursive callback would be counted without recursing forever.
        destroy_resource(core.device, {r});
        flush(core.device);
    }
}

HRESULT on_allocate(HANDLE device, AllocateArgs* args) {
    assert(!static_cast<Client*>(device)->lock);
    assert(args->count == 1 && args->infos->memory);
    assert(args->infos->size == sizeof(SharedTexture));
    frames.texture = *static_cast<SharedTexture*>(args->infos->data);
    if (frames.reject_allocation) return E_OUTOFMEMORY;
    args->infos->handle = 7 + frames.allocations++;
    if (args->resource) frames.original = args->infos->handle;
    return S_OK;
}

HRESULT on_deallocate(HANDLE device, const void* data) {
    assert(!static_cast<Client*>(device)->lock);
    struct { HANDLE resource; UINT count; const UINT* list; } args;
    memcpy(&args, data, sizeof args);
    assert((args.count == 1 || args.count == 2) && args.list);
    frames.released = args.list[0];
    frames.opened = args.count == 2 ? args.list[1] : 0;
    frames.events.push_back(Deallocate);
    return S_OK;
}

HRESULT on_present(HANDLE device, PresentCallbackArgs* args) {
    assert(!static_cast<Client*>(device)->lock);
    assert(args->from && (!frames.pending || frames.pending == args->from));
    assert(hdr.completed != hdr.submitted);  // even the unarmed path leaves the wait to the kernel
    if (frames.callback_result >= 0) {
        if (frames.pending || frames.defer_unarmed) frames.queued = hdr.submitted;
        else hdr.completed = hdr.submitted;  // synchronous kernel path
    }
    frames.from = args->from;
    frames.to = args->to;
    frames.events.push_back(Callback);
    return frames.callback_result;
}

// Each call copies its inputs in order and submits exactly once, even if DXGI rejects the callback.
void check_present(Present1Args& args, std::initializer_list<FrameEvent> order) {
    dev(args.device).client->wake();  // Include any earlier commands in the published starting position.
    u32 at = hdr.head;
    const u32 serial = hdr.submitted + 1;
    const bool outstanding = frames.pending && !frames.queued && hdr.completed != frames.serial;
    const HRESULT result = present1(&args);
    assert(result == frames.callback_result);
    frames.expect(order);
    assert(frames.shown_head == at);
    if (outstanding) assert(frames.wait_head == at);  // wait for the old copy before pushing a new one
    for (UINT i = 0; i < args.count; ++i) {
        const auto& r = *static_cast<Resource*>(args.from[i].resource.p);
        const auto& s = *r.surface;
        const auto& cmd = *reinterpret_cast<const PresentCmd*>(shared.ring + at % kRingSize);
        assert(cmd.op == Op::Present && cmd.size == sizeof cmd && cmd.image == r.id);
        assert(cmd.to.arena == s.memory.arena && cmd.to.offset == s.memory.offset && cmd.pitch == s.pitch);
        assert(s.lent == (frames.pending == s.allocation));
        assert(s.serial == serial);
        if (i + 1 == args.count) assert(frames.from == s.allocation);
        at += sizeof cmd;
    }
    const auto& flush = *reinterpret_cast<const FlushCmd*>(shared.ring + at % kRingSize);
    assert(flush.op == Op::Flush && flush.size == sizeof flush && flush.serial == serial && hdr.submitted == serial);
    assert(hdr.head == at + sizeof flush);
    assert(frames.to == (args.to.p ? static_cast<Resource*>(args.to.p)->surface->allocation : 0));
}

void test_destroy_frame(Client& c, Handle h, Resource& image, bool fail_drain) {
    const Slice memory = image.surface->memory;
    const UINT allocation = image.surface->allocation;
    assert(image.surface->lent && frames.pending == allocation);
    frames.reject_drain = fail_drain;
    destroy_resource(h, {&image});
    frames.expect({Drain, Deallocate});
    assert(!image.id && frames.released == allocation);
    assert(frames.pending == (fail_drain ? allocation : 0));

    // A successful drain retires the slice with the destruction submission. A failed drain keeps it out of the pool.
    const Slice early = c.take(memory.size, Readback);
    assert(early && (early.arena != memory.arena || early.offset != memory.offset));
    hdr.completed = c.flush();
    const Slice next = c.take(memory.size, Readback);
    const bool reused = next.arena == memory.arena && next.offset == memory.offset;
    assert(next && reused == !fail_drain);
}

void test_frame(Client& c, Handle h) {
    Resource r{};
    r.buffer = true;
    r.bytes = 8;
    r.memory = c.take(r.bytes, Upload);
    memcpy(c.at(r.memory), "abcdefgh", 8);
    Box box{2, 0, 0, 6, 1, 1};
    update(h, {&r}, 0, &box, "1234", 0, 0);
    assert(!memcmp(c.at(r.memory), "ab1234gh", 8));

    Query q{};
    q.kind = QTimestamp;
    end_query(h, {&q});
    Slice first = q.result;
    end_query(h, {&q});
    assert(q.result.offset != first.offset);
    Slice second = q.result;
    query_data(h, {&q}, nullptr, 0, 1);
    assert(error == kStillDrawing && hdr.submitted == 2);

    // The shared texture gets its readback at creation, the ordinary one on first present.
    Resource image{}, other{};
    MipInfo mip{16, 16, 1, 16, 16, 1};
    CreateResourceArgs create{};
    create.mips = &mip, create.dimension = kTexture2D, create.format = 28, create.misc = 2;
    error = S_OK;
    create_resource(h, &create, {&image}, {&image});
    create.misc = 0;
    create_resource(h, &create, {&other}, {&other});
    assert(error == S_OK && image.surface && !other.surface && image.id != other.id);
    const Slice readback = image.surface->memory;
    assert(g_shares.find(image.id) && readback && readback.kind == Readback);
    Surface1 from[] = {{{&image}, 0}, {{&other}, 0}};
    Present1Args args{};
    args.device = h, args.from = from, args.count = 2;
    check_present(args, {Shown, Callback, Retire});
    assert(waits == 1 && hdr.submitted == 3 && frames.allocations == 2);
    assert(readback.arena != other.surface->memory.arena || readback.offset != other.surface->memory.offset);
    end_query(h, {&q});
    assert(q.result.offset == second.offset && q.result.arena == second.arena);

    // With no processing callback, Flush still submits and Present still calls DXGI.
    const auto process = dev(h).process;
    dev(h).process = nullptr;
    const u32 serial = c.serial();
    flush(h);
    frames.expect({});
    assert(hdr.submitted == serial);
    args.count = 1;
    frames.reject_arm = true;
    check_present(args, {Shown, Arm, Callback});
    frames.reject_arm = false;
    dev(h).process = process;

    // DXGI can reject the callback without ever consuming the loan. Reuse must still fence the copy.
    frames.callback_result = E_FAIL;
    check_present(args, {Shown, Arm, Callback});
    frames.callback_result = S_OK;
    const u32 head = hdr.head, copy = frames.serial;
    frames.reject_drain = true;
    assert(present1(&args) == kDeviceRemoved);
    frames.expect({Shown, Drain});
    assert(image.surface->lent && image.surface->serial == copy && hdr.completed != copy);
    assert(hdr.head == head && hdr.submitted == copy && !hdr.lost);
    frames.reject_drain = false;
    c.flush();  // An unrelated submission must not move the fence for this loan.
    check_present(args, {Shown, Drain, Wait, Arm, Callback, Retire});
    assert(hdr.completed == copy);
    check_present(args, {Shown, Drain, Arm, Callback, Retire});
    hdr.completed = hdr.submitted;  // GPU completion alone does not end the kernel's loan.
    check_present(args, {Shown, Drain, Arm, Callback, Retire});
    assert(image.surface->memory.arena == readback.arena && image.surface->memory.offset == readback.offset);

    // Drain the first source before copying it. Only the last source triggers a flush and a callback.
    args.count = 2;
    check_present(args, {Shown, Drain, Callback, Retire});
    args.count = 1;
    args.to = {&other};
    check_present(args, {Shown, Callback, Retire});
    args.to = {};
    check_present(args, {Shown, Arm, Callback, Retire});
    test_destroy_frame(c, h, image, false);

    // The original Present entry point also lends a single source without a destination.
    PresentArgs single{};
    single.device = h, single.from = {&other};
    assert(present(&single) == S_OK);
    frames.expect({Shown, Arm, Callback, Retire});
    assert(frames.from == other.surface->allocation && !frames.to && frames.allocations == 2);
    test_destroy_frame(c, h, other, true);
    frames = {};
}

void test_unarmed_frame(Client& c, Handle h) {
    Resource image{};
    MipInfo mip{16, 16, 1};
    CreateResourceArgs create{};
    create.mips = &mip, create.dimension = kTexture2D, create.format = 28;
    create_resource(h, &create, {&image}, {&image});
    Surface1 from{{&image}, 0};
    Present1Args args{};
    args.device = h, args.from = &from, args.count = 1;
    frames.reject_arm = frames.defer_unarmed = true;
    check_present(args, {Shown, Arm, Callback, Retire});
    const u32 head = hdr.head;
    frames.reject_shown = true;
    assert(present1(&args) == kDeviceRemoved && hdr.head == head);
    frames.expect({Shown});
    frames.reject_shown = false;

    // Four 8 ms waits give the runtime 8 ms less an eighth and 1 ms.
    frames.remaining = 8000;
    for (int i = 0; i < 3; ++i) check_present(args, {Shown, Arm, Callback, Retire});
    check_present(args, {Shown, Arm, Callback, Retire, Pace});
    assert(frames.pace == 6000 && dev(h).pace.kept == frames.pace);

    // Rotation propagates the copy fence even on kernels without ArmFrame.
    // A GPU upload stays ordered in the ring. A CPU read needs the fence.
    Resource last = image;
    last.surface = nullptr;
    Handle buffers[] = {{&image}, {&last}};
    RotateArgs rotation{h, buffers, 2};
    assert(rotate(&rotation) == S_OK && last.shown_busy == frames.queued);
    const u32 at = hdr.head;
    copy(h, {&image}, {&last});
    frames.expect({});
    c.wake();
    assert(hdr.head == at + sizeof(TransferCmd));
    auto& upload = *reinterpret_cast<const TransferCmd*>(shared.ring + at % kRingSize);
    assert(upload.op == Op::ImageUpload && upload.at.offset == last.shown.offset);
    Resource cpu = last;
    cpu.staging = true, cpu.shown = {}, cpu.memory = c.take(1024, Readback);
    copy(h, {&cpu}, {&last});
    frames.expect({Wait});
    assert(hdr.completed == last.shown_busy);
    destroy_resource(h, {&image});
    frames.expect({Shown, Shown, Deallocate});  // bounded wait followed by a nonblocking check
    assert(!frames.queued);
    c.give(cpu.memory);
    frames = {};
}

void test_shared_planes(Client& c, Handle h) {
    Device other{};
    other.client = &c, other.context = c.new_id(Contexts);
    other.runtime = dev(h).runtime, other.callbacks = dev(h).callbacks, other.kernel = dev(h).kernel;
    for (UINT format : {103u, 104u, 105u}) {
        Resource owner{}, opened{};
        MipInfo mip{16, 16, 1};
        CreateResourceArgs create{};
        create.mips = &mip, create.dimension = kTexture2D, create.format = format, create.misc = 2;
        error = S_OK;
        create_resource(h, &create, {&owner}, {&owner});
        const UINT pitch = format == 103 ? 16 : 32;
        assert(error == S_OK && owner.surface && owner.colors && frames.texture.colors == owner.colors);
        assert(frames.texture.what[5] == pitch && frames.texture.what[6] == pitch * 24);
        assert(owner.surface->memory.size >= pitch * 24);
        OpenedAllocation info{99, &frames.texture, sizeof(SharedTexture)};
        OpenResourceArgs args{1, &info};
        open_resource({&other}, &args, {&opened}, {});
        assert(error == S_OK && opened.id == owner.id && opened.colors == owner.colors);
        destroy_resource(h, {&owner});
        frames.expect({Deallocate});
        assert(g_shares.find(opened.id)->users == 1);
        c.wake();
        const u32 at = hdr.head;
        destroy_resource({&other}, {&opened});
        frames.expect({Deallocate});
        assert(g_shares.all.empty() && frames.released == info.handle);
        c.wake();
        assert(hdr.head == at + sizeof(ContextCmd) + 2 * sizeof(ObjectCmd));
        auto* cmd = reinterpret_cast<const ObjectCmd*>(shared.ring + at % kRingSize + sizeof(ContextCmd));
        assert(cmd[0].op == Op::DestroyImage && cmd[0].id == frames.texture.image);
        assert(cmd[1].op == Op::DestroyImage && cmd[1].id == frames.texture.colors);
    }
    // A failed kernel allocation must also undo the share and its two images.
    Resource image{};
    MipInfo mip{16, 16, 1};
    CreateResourceArgs create{};
    create.mips = &mip, create.dimension = kTexture2D, create.format = 103, create.misc = 2;
    frames.reject_allocation = true;
    create_resource(h, &create, {&image}, {&image});
    assert(error == E_OUTOFMEMORY && !image.id && !image.colors && !image.surface && g_shares.all.empty());
    frames.reject_allocation = false;
    error = S_OK;

    // Presenting an opened image needs a private readback on the second device.
    create.format = 28;
    create_resource(h, &create, {&image}, {&image});
    Resource opened{};
    OpenedAllocation info{99, &frames.texture, sizeof(SharedTexture)};
    OpenResourceArgs args{1, &info};
    open_resource({&other}, &args, {&opened}, {});
    destroy_resource(h, {&image});
    frames.expect({Deallocate});
    other.dxgi = dev(h).dxgi;
    PresentArgs single{};
    single.device = {&other}, single.from = {&opened};
    assert(error == S_OK && present(&single) == S_OK);
    frames.expect({Shown, Arm, Callback});
    const UINT readback = opened.surface->allocation;
    destroy_resource({&other}, {&opened});
    frames.expect({Drain, Deallocate});
    assert(frames.released == readback && frames.opened == info.handle && g_shares.all.empty());
    destroy_device({&other});
    frames = {};
}

void test_flush(Client& c, Handle h) {
    Resource image{};
    MipInfo mip{16, 16, 1, 16, 16, 1};
    CreateResourceArgs create{};
    create.mips = &mip, create.dimension = kTexture2D, create.format = 28;
    create_resource(h, &create, {&image}, {&image});
    c.wake();
    const u32 id = image.id, at = hdr.head, serial = c.serial();
    assert(id);

    // The outer flush must be published before the runtime destroys the image.
    // Its nested flush submits the destruction without calling the runtime again.
    core.deferred = &image;
    flush(h);
    frames.expect({Retire});
    assert(!core.deferred && !image.id);
    const auto* outer = reinterpret_cast<const FlushCmd*>(shared.ring + at % kRingSize);
    const auto* destroy = reinterpret_cast<const ObjectCmd*>(outer + 1);
    const auto* inner = reinterpret_cast<const FlushCmd*>(destroy + 1);
    assert(outer->op == Op::Flush && outer->serial == serial);
    assert(destroy->op == Op::DestroyImage && destroy->id == id);
    assert(inner->op == Op::Flush && inner->serial == serial + 1 && hdr.submitted == inner->serial);
    assert(hdr.head == at + sizeof *outer + sizeof *destroy + sizeof *inner);

    // The guard must be clear again on the next explicit flush.
    assert(flush1(h, 0));
    frames.expect({Retire});
    assert(hdr.submitted == serial + 2);
    assert(flush2(h, 0, 0));
    frames.expect({Retire});
    assert(hdr.submitted == serial + 3);
}

void test_lost(Client& c, Handle h) {
    // Fill to the end, then stall the reader on a full ring.
    hdr.tail = hdr.head;
    c.command<Command>(Op::Pad, kRingSize - hdr.head % kRingSize - sizeof(Command));
    c.push();
    c.wake();
    hdr.tail = hdr.head;
    c.command<Command>(Op::Pad, kRingSize - sizeof(Command));
    c.push();
    const u32 tail = hdr.tail;
    assert(!c.wait(c.serial()) && polls == 2 && hdr.tail == tail);
    hdr.completed = hdr.submitted;  // the server also advances completed to wake waiters on exit
    assert(!c.wait(hdr.completed));
    Query q{};
    q.ended = true, q.serial = hdr.completed;
    query_data(h, {&q}, nullptr, 0, 1);
    assert(error == kDeviceRemoved);
    Resource r{};
    r.staging = true, r.busy = c.serial();
    error = S_OK;
    Mapped m{};
    map(h, {&r}, 0, 1, 0x100000, &m);
    assert(error == kDeviceRemoved && !m.data);

    assert(c.lost() && dev(h).process);
    flush(h);
    frames.expect({});
    Surface surface{};
    Resource image{};
    image.mips = image.layers = 1, image.surface = &surface;
    PresentArgs args{};
    args.device = h, args.from = {&image};
    assert(present(&args) == kDeviceRemoved);
    frames.expect({});
}
}  // namespace

extern "C" long NtDisplayString(void*) { return 0; }
void* GetProcAddress(HANDLE, const char*) { return reinterpret_cast<void*>(fake_escape); }
void Sleep(UINT) { ++sleeps; assert(sleeps < 1024); }

int main() {
    hdr.head = ~7u;
    hdr.tail = hdr.head;
    Client& c = *Client::get();
    test_wrap(c);
    test_publication(c);
    test_wait_wakes(c);
    test_textures(c);
    test_reclaim(c);
    Device d{};
    core.device = {&d};
    void* callbacks[35] = {fn(on_error)};
    callbacks[34] = fn(on_process);  // pfnPerformAmortizedProcessingCb
    void* dxgi[] = {fn(on_present)};
    void* kernel[15] = {fn(on_allocate), fn(on_deallocate)};
    kernel[14] = fn(on_create_context);
    void* funcs[kFunctions]{}, *dxgi_funcs[21]{};
    CreateDeviceArgs args{};
    args.runtime = {&c}, args.interface_version = k2_0, args.kernel = kernel, args.funcs = funcs;
    args.device = core.device, args.dxgi = {dxgi, dxgi_funcs}, args.core = {&core}, args.core_callbacks = callbacks;
    const HRESULT result = create_device({}, &args);
    assert(result == S_OK && d.process == on_process);
    test_frame(c, core.device);
    test_unarmed_frame(c, core.device);
    test_shared_planes(c, core.device);
    test_flush(c, core.device);
    test_lost(c, core.device);
}
