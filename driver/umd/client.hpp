// The driver's side of the ring and of the shared memory (common/protocol.hpp).
#pragma once
#include <windows.h>

#include <vector>

#include "../common/protocol.hpp"

using gpu::u32;
using gpu::u64;
using gpu::u8;

void say(const char* f, ...);

// Memory both the program and the GPU see.
struct Slice {
    u32 arena = 0, offset = 0, size = 0;
    u8 kind = 0;
    explicit operator bool() const { return arena; }
    gpu::Place place(u32 more = 0) const { return {arena, offset + more}; }
};

class Client {
public:
    static Client* get();  // connects; null when there is no GPU process

    // Everything below is under this lock.
    SRWLOCK lock = SRWLOCK_INIT;
    const gpu::Header& header() const { return *header_; }

    // Fill one 8-byte-aligned command before push(). The reader sees batches on wake() or flush().
    void* reserve(u32 size);
    void push();
    template <typename T>
    T* command(gpu::Op op, u64 extra = 0) {
        static_assert(sizeof(T) <= gpu::kRingSize);
        if (extra > gpu::kRingSize - sizeof(T)) return nullptr;
        u32 size = (sizeof(T) + u32(extra) + 7) & ~7u;
        T* c = static_cast<T*>(reserve(size));
        c->op = op;
        c->size = size;
        return c;
    }

    u32 serial() const { return serial_; }  // of the submission that is being put together
    u32 flush(bool wake_now = true);        // returns the number of the submission it has ended
    void wake();
    // Record long passes while the application is still issuing draws. This
    // does not submit, retire resources or interrupt a tile render pass.
    void drew() {
        if (!(++draws_ & 31)) wake();
    }
    void dispatched() { ++dispatches_; }
    void pass_boundary();
    bool done(u32 serial) const {
        return int(cached_completed_ - serial) >= 0 || int(completed() - serial) >= 0;
    }
    bool wait(u32 serial);                  // flushes if it has to
    bool lend_frame(u32 allocation, u32 serial) {
        u64 p = 0;
        return escape(gpu::Escape::ArmFrame, allocation, serial, p);
    }
    bool drain_frame(u32 allocation) {
        u32 b = 0;
        u64 p = 0;
        return escape(gpu::Escape::DrainFrame, allocation, b, p);
    }
    bool known(u32 allocation) {  // to the kernel: Escape::Known
        u32 b = 0;
        u64 p = 0;
        return escape(gpu::Escape::Known, allocation, b, p) && b;
    }
    // Waits, for at most that many microseconds, until the kernel has read all frames that were presented: Escape::Shown. Returns for
    // how many microseconds the last one has been in its window: 0 if it came there only now, or has not yet.
    bool shown(u32 limit, u32& ago) {
        ago = 0;
        u64 p = 0;
        return escape(gpu::Escape::Shown, limit, ago, p);
    }
    u32 shown(u32 limit = ~0u) {
        u32 ago;
        return shown(limit, ago) ? ago : 0;
    }
    // Wait also checks the socket. Probe the open serial without flushing it.
    bool reader_alive(u32 blocked_bytes = 0) {
        u32 timeout = 0;
        u64 p = blocked_bytes;
        return !lost() && escape(gpu::Escape::Wait, serial_, timeout, p) && !lost();
    }
    // Repeated GetData can be the only wait on a submitted query. Preserve
    // nonblocking semantics while letting the kernel track that submission.
    bool poll_submission(u32 serial) {
        if (serial == serial_) return reader_alive();
        u32 timeout = 0;
        u64 p = gpu::Escape::kPollSubmission;
        return !lost() && escape(gpu::Escape::Wait, serial, timeout, p) && !lost();
    }
    bool lost() const { return __atomic_load_n(&header_->lost, __ATOMIC_ACQUIRE); }

    Slice take(u32 size, gpu::ArenaKind kind) { return allocate(size, kind, false); }
    Slice take_texels(u32 size) { return allocate(size, gpu::Upload, true); }
    void give_texels(const Slice& s);  // after pushing ImageUpload; may end the submission
    void give(const Slice& s);  // once the current submission is done
    u8* at(const Slice& s) const { return bases_[s.arena] + s.offset; }

    u32 new_id(int table);
    void free_id(int table, u32 id) { ids_[table].free.push_back(id); }
    u32 context = 0;  // whose commands these are

private:
#ifdef _WIN32
    static BOOL WINAPI init_once(PINIT_ONCE, void*, void**);
#endif
    bool connect();
    bool escape(u32 op, u32 a, u32& b, u64& p);
    void publish();
    void wait_for_room(u32 size);
    u32 completed() const {
        cached_completed_ = __atomic_load_n(&header_->completed, __ATOMIC_ACQUIRE);
        return cached_completed_;
    }
    u32 add_arena(gpu::ArenaKind kind, u32 required, u32& room);
    Slice allocate(u32 size, gpu::ArenaKind kind, bool texels);
    bool reclaim();  // false if the reader was lost

    gpu::Header* header_ = nullptr;
    u8* ring_ = nullptr;
    bool wait_wakes_ = false;
    u32 head_ = 0, published_head_ = 0, cached_tail_ = 0;
    mutable u32 cached_completed_ = 0;
    u32 pending_ = 0, serial_ = 1;
    u32 draws_ = 0, dispatches_ = 0;
    std::vector<u8*> bases_{nullptr};

    struct Range { u32 arena, offset, size; };
    struct Pool {
        std::vector<Slice> free[16];  // of 256 bytes, 512, ... up to 4 MB
        Range bump{};
        std::vector<Range> big;       // free parts of the arenas for larger ones
    } pools_[2];
    struct Used { Slice slice; u32 serial; };
    std::vector<Used> used_;          // power-of-two ring buffer in submission order
    u32 used_head_ = 0, used_tail_ = 0, used_count_ = 0;
    u64 used_bytes_ = 0;
    u64 texel_bytes_ = 0;             // temporary texture space in the current submission
    u32 texel_batches_[3]{};          // newest full batch first
    u32 pending_batches_ = 0;         // at most the three tracked above
    struct Ids { u32 next = 1; std::vector<u32> free; } ids_[16];
};

struct Locked {
    Client& c;
    explicit Locked(Client& c) : c(c) { AcquireSRWLockExclusive(&c.lock); }
    ~Locked() { ReleaseSRWLockExclusive(&c.lock); }
};
