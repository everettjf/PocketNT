#include "client.hpp"

#include <stdio.h>

extern "C" __declspec(dllimport) long WINAPI NtDisplayString(void*);
void say(const char* f, ...) {
    char s[300];
    va_list a;
    va_start(a, f);
    vsnprintf(s, sizeof s, f, a);
    va_end(a);
    WCHAR w[300];
    int n = 0;
    for (; s[n]; ++n) w[n] = WCHAR(s[n]);
    struct { USHORT size, room; WCHAR* text; } u = {USHORT(n * 2), USHORT(n * 2), w};
    NtDisplayString(&u);
}

namespace {
struct KmtEscape {  // D3DKMT_ESCAPE
    UINT adapter, device, type, flags;
    void* data;
    UINT size, context;
};
LONG(WINAPI* g_escape)(const KmtEscape*);
constexpr u32 kArena = 64u << 20, kLargest = 4u << 20;
constexpr u32 kTexelBatch = 32u << 20;
constexpr u32 kInFlight = 256u << 20;
}  // namespace

bool Client::escape(u32 op, u32 a, u32& b, u64& p) {
    gpu::Escape e{gpu::Escape::kMagic, op, a, b, p};
    KmtEscape k{gpu::kGpuAdapter, 0, 0, 0, &e, sizeof e, 0};
    LONG s = g_escape(&k);
    b = e.b;
    p = e.p;
    return s >= 0;
}

bool Client::connect() {
    g_escape = reinterpret_cast<decltype(g_escape)>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "D3DKMTEscape")));
    u32 b = 0;
    u64 p = 0;
    if (!g_escape || !escape(gpu::Escape::Connect, 0, b, p)) return false;
    header_ = reinterpret_cast<gpu::Header*>(p);
    ring_ = reinterpret_cast<u8*>(p) + gpu::kHeader;
    head_ = published_head_ = __atomic_load_n(&header_->head, __ATOMIC_ACQUIRE);
    cached_tail_ = __atomic_load_n(&header_->tail, __ATOMIC_ACQUIRE);
    cached_completed_ = __atomic_load_n(&header_->completed, __ATOMIC_ACQUIRE);
    serial_ = __atomic_load_n(&header_->submitted, __ATOMIC_ACQUIRE) + 1;
    wait_wakes_ = (b & 1) != 0;
    used_.resize(8192);
    for (auto& pool : pools_)
        for (auto& fl : pool.free) fl.reserve(256);
    return true;
}

#ifdef _WIN32
static Client* g_client = nullptr;
BOOL WINAPI Client::init_once(PINIT_ONCE, void*, void**) {
    auto* c = new Client;
    if (c->connect()) g_client = c;
    else delete c;
    return TRUE;
}

Client* Client::get() {
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&once, &Client::init_once, nullptr, nullptr);
    return g_client;
}
#else
// The host tests have no Windows one-time initialization API.
Client* Client::get() {
    static Client client;
    static const bool connected = client.connect();
    return connected ? &client : nullptr;
}
#endif

void Client::publish() {
    if (published_head_ == head_) return;
    __atomic_store_n(&header_->head, head_, __ATOMIC_RELEASE);
    published_head_ = head_;
}

void Client::wake() {
    publish();
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (!__atomic_load_n(&header_->sleeping, __ATOMIC_RELAXED) || !__atomic_exchange_n(&header_->sleeping, 0u, __ATOMIC_ACQ_REL)) return;
    u32 b = 0;
    u64 p = 0;
    escape(gpu::Escape::Wake, 0, b, p);
}

void Client::wait_for_room(u32 size) {
    for (u32 spins = 0; ; ++spins) {
        if (lost()) {
            cached_tail_ = head_;  // Nobody reads any more. Leave the shared tail to the reader.
            return;
        }
        cached_tail_ = __atomic_load_n(&header_->tail, __ATOMIC_ACQUIRE);
        if (head_ - cached_tail_ <= gpu::kRingSize - size) return;
        if (!spins) wake();  // Publish even a short batch (or pad) before blocking.
        if (spins < 100) YieldProcessor();
        else {
            Sleep(1);
            if (!(spins & 255)) reader_alive(size);
        }
    }
}

void* Client::reserve(u32 size) {
    if (!size || size > gpu::kRingSize || (size & 7)) return nullptr;
    u32 at = head_ & (gpu::kRingSize - 1), left = gpu::kRingSize - at;
    if (size > left) {
        // The pad and the command together can exceed the entire ring. Let the reader
        // consume the pad before waiting for the contiguous space at the beginning.
        if (head_ - cached_tail_ > gpu::kRingSize - left) wait_for_room(left);
        auto* pad = reinterpret_cast<gpu::Command*>(ring_ + at);
        pad->op = gpu::Op::Pad;
        pad->size = left;
        head_ += left;
        at = 0;
    }
    if (head_ - cached_tail_ > gpu::kRingSize - size) wait_for_room(size);
    pending_ = size;
    return ring_ + at;
}

void Client::push() {
    head_ += pending_;
    // A kilobyte at a time, so the Vulkan process works alongside without sharing the cache line of head on every command.
    if (head_ - published_head_ >= 1024) wake();
}

// Without a flush the Vulkan reader may sleep until Present. Start work on the
// first passes while the program builds the rest of a large frame. Prefer a
// target change over splitting a tile render pass in the middle of its draws.
void Client::pass_boundary() {
    // If the queue is idle, start a substantial compute pass as soon as the
    // application sets up its first render target. Leave mixed passes intact.
    const bool compute = !draws_ && dispatches_ >= 32;
    if ((draws_ >= 192 || compute) && serial_ - completed() <= (compute ? 1u : 2u) && !lost()) flush();
}

u32 Client::flush(bool wake_now) {
    auto* c = command<gpu::FlushCmd>(gpu::Op::Flush);
    c->serial = serial_;
    head_ += pending_;
    publish();  // Do not let push() wake a kernel that will wake the reader in Wait.
    texel_bytes_ = 0;
    draws_ = dispatches_ = 0;
    __atomic_store_n(&header_->submitted, serial_, __ATOMIC_RELEASE);
    if (wake_now) wake();
    return serial_++;
}

bool Client::wait(u32 serial) {
    if (lost()) return false;
    if (int(serial - serial_) >= 0) {
        flush(!wait_wakes_);
        if (wait_wakes_) __atomic_thread_fence(__ATOMIC_SEQ_CST);  // wake() already fences on older kernels
    } else if (done(serial)) {
        return !lost();
    } else if (published_head_ != head_) {
        if (wait_wakes_) {
            publish();
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
        } else wake();
    }
    if (!__atomic_load_n(&header_->sleeping, __ATOMIC_RELAXED)) {
        for (int i = 0; i < 500; ++i) {
            if (done(serial)) return !lost();  // the server also advances completed on failure
            YieldProcessor();
        }
    }
    while (!done(serial)) {
        if (lost()) return false;
        u32 b = 1000;
        u64 p = 0;
        if (!escape(gpu::Escape::Wait, serial, b, p)) return false;
    }
    return !lost();
}

u32 Client::add_arena(gpu::ArenaKind kind, u32 required, u32& room) {
    if (lost()) return 0;
    u32 b = 0;
    u64 p = u64(room) + gpu::kArenaTail;
    if (!escape(gpu::Escape::AddArena, kind, b, p)) {
        if (lost()) return 0;
        // Some drivers accept 64 MiB but not the extra tail. Retry once only
        // if the rounded slice still fits with the tail reserved inside it.
        if (room == kArena && required <= kArena - gpu::kArenaTail) {
            room = kArena - gpu::kArenaTail;
            return add_arena(kind, required, room);
        }
        say("[pntd3d] no memory for %u MB", u32((u64(room) + gpu::kArenaTail) >> 20));
        return 0;
    }
    if (lost()) return 0;
    if (bases_.size() <= b) bases_.resize(b + 1);
    bases_[b] = reinterpret_cast<u8*>(p);
    return b;
}

bool Client::reclaim() {
    if (!used_count_ || used_[used_head_].serial == serial_) return !lost();
    const u32 finished = completed();  // one acquire for all the slices of the completed submissions
    if (lost()) return false;  // the reader also advances completed on failure
    while (pending_batches_ && int(finished - texel_batches_[pending_batches_ - 1]) >= 0) --pending_batches_;
    const u32 mask = u32(used_.size() - 1);
    while (used_count_ && int(finished - used_[used_head_].serial) >= 0) {
        const Slice s = used_[used_head_].slice;
        used_head_ = (used_head_ + 1) & mask;
        --used_count_;
        used_bytes_ -= s.size;
        Pool& p = pools_[s.kind];
        if (s.size <= kLargest) {
            p.free[__builtin_ctz(s.size) - 8].push_back(s);
            continue;
        }
        size_t i = 0;
        while (i < p.big.size() && (p.big[i].arena < s.arena || (p.big[i].arena == s.arena && p.big[i].offset < s.offset))) ++i;
        p.big.insert(p.big.begin() + long(i), {s.arena, s.offset, s.size});
        auto join = [&](size_t a) {
            auto &x = p.big[a], &y = p.big[a + 1];
            if (x.arena != y.arena || x.offset + x.size != y.offset) return;
            x.size += y.size;
            p.big.erase(p.big.begin() + long(a) + 1);
        };
        if (i + 1 < p.big.size()) join(i);
        if (i > 0) join(i - 1);
    }
    return !lost();
}

Slice Client::allocate(u32 size, gpu::ArenaKind kind, bool texels) {
    if (lost()) return {};
    Pool& p = pools_[kind];
    // Keep the tail outside the two batches. Otherwise even two 32 MiB uploads
    // need two arenas, both of which stay mapped for the life of the client.
    u32 room = texels ? kArena : kArena - gpu::kArenaTail;
    u32 target;
    auto pressure = [&](u32& serial) {
        // Only throttle a stream that's about to grow. Retire at least two
        // batches per wait and leave the newest one running.
        if (texels && pending_batches_ == 3) {
            serial = texel_batches_[1];
            return true;
        }
        if (used_bytes_ <= kInFlight || !used_count_) return false;
        serial = used_[used_head_].serial;
        return true;
    };
    if (size < 256) size = 256;
    if (size <= kLargest) {
        u32 c = 32 - u32(__builtin_clz(size - 1));  // rounded up to a power of two
        size = 1u << c;
        if (p.free[c - 8].empty() && !reclaim()) return {};
        const bool bump_short = p.bump.size < size;
        auto take_free = [&]() -> Slice {
            // Split only on a bump miss. Try the nearest class first and stop
            // at 4x so tiny requests can't carve up large recycled slices.
            const u32 last = bump_short ? c + 2 : c;
            u32 b = c;
            while (p.free[b - 8].empty()) {
                if (b == last || (1u << b) >= kLargest) return {};
                ++b;
            }
            auto& f = p.free[b - 8];
            Slice s = f.back();
            f.pop_back();
            while (b > c) {
                --b;
                s.size /= 2;
                p.free[b - 8].push_back({s.arena, s.offset + s.size, s.size, s.kind});
            }
            return s;
        };
        if (Slice s = take_free()) return s;
        if ((!texels || bump_short) && pressure(target)) {
            if (!wait(target) || !reclaim()) return {};
            if (Slice s = take_free()) return s;
        }
        if (bump_short) {  // what is left of the old one goes to the lists
            while (p.bump.size >= 256) {
                u32 part = 1u << (31 - __builtin_clz(p.bump.size));
                if (part > kLargest) part = kLargest;
                p.free[__builtin_ctz(part) - 8].push_back({p.bump.arena, p.bump.offset, part, u8(kind)});
                p.bump.offset += part, p.bump.size -= part;
            }
            u32 a = add_arena(kind, size, room);
            if (!a) return {};
            p.bump = {a, 0, room};
        }
        Slice s{p.bump.arena, p.bump.offset, size, u8(kind)};
        p.bump.offset += size, p.bump.size -= size;
        return s;
    }
    if (size > 0xFFFF0000u) return {};
    size = (size + 0xFFFF) & ~0xFFFFu;
    for (int pass = 0; ; ++pass) {
        for (size_t i = 0; i < p.big.size(); ++i) {
            Range& r = p.big[i];
            if (r.size < size) continue;
            Slice s{r.arena, r.offset, size, u8(kind)};
            r.offset += size, r.size -= size;
            if (!r.size) p.big.erase(p.big.begin() + long(i));
            return s;
        }
        if (pass == 0) {
            if (!reclaim()) return {};
        } else if (pass == 1 && pressure(target)) {
            // Search the coalesced ranges before forcing a submission under pressure.
            if (!wait(target) || !reclaim()) return {};
        } else {
            if (size > room) room = size;
            u32 a = add_arena(kind, size, room);
            if (!a) return {};
            if (room > size) p.big.push_back({a, size, room - size});
            return {a, 0, size, u8(kind)};
        }
    }
}

void Client::give(const Slice& s) {
    if (!s) return;
    if (used_count_ == used_.size()) {
        if (!reclaim()) return;
        if (used_count_ == used_.size()) {
            const size_t old_cap = used_.size();
            std::vector<Used> grown(old_cap * 2);
            const u32 mask = u32(old_cap - 1);
            for (u32 i = 0; i < used_count_; ++i) grown[i] = used_[(used_head_ + i) & mask];
            used_.swap(grown);
            used_head_ = 0;
            used_tail_ = used_count_;
        }
    }
    used_[used_tail_] = {s, serial_};
    used_tail_ = (used_tail_ + 1) & u32(used_.size() - 1);
    ++used_count_;
    used_bytes_ += s.size;
}

void Client::give_texels(const Slice& s) {
    give(s);  // the upload belongs to the submission about to end
    texel_bytes_ += s.size;
    if (texel_bytes_ < kTexelBatch) return;
    texel_batches_[2] = texel_batches_[1];
    texel_batches_[1] = texel_batches_[0];
    texel_batches_[0] = flush();
    if (pending_batches_ < 3) ++pending_batches_;
    reclaim();  // never wait at a batch boundary
}

u32 Client::new_id(int table) {
    auto& t = ids_[table];
    if (t.free.empty()) return t.next++;
    u32 id = t.free.back();
    t.free.pop_back();
    return id;
}
