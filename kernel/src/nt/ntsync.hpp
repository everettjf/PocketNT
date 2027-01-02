// Optional Linux /dev/ntsync (6.14+) fast path for in-process NT Events, Semaphores, and Mutants.
#pragma once
#include <cstdint>

#include "../nt.hpp"

namespace pn::ntsync {

// Opens /dev/ntsync once (cached). Returns the device fd (>= 0) or -1 if unavailable.
int dev_fd();
inline bool available() { return dev_fd() >= 0; }

// Object creation (returns fd >= 0 or -1 on failure).
int create_event(bool manual, bool signaled);
int create_semaphore(u32 count, u32 max);
int create_mutex(u32 owner_tid, u32 count);

// Event operations.
bool event_set(int fd, u32* prev = nullptr);
bool event_reset(int fd, u32* prev = nullptr);
bool event_pulse(int fd, u32* prev = nullptr);
bool event_read(int fd, bool* manual, bool* signaled);

// Semaphore operations.
bool sem_release(int fd, u32 add, i32* prev = nullptr);
bool sem_read(int fd, i32* count, i32* max);

// Mutex operations.
bool mutex_unlock(int fd, u32 owner_tid, i32* prev_depth = nullptr);
bool mutex_kill(int fd, u32 owner_tid);
bool mutex_read(int fd, u32* owner_tid, u32* count, bool* abandoned = nullptr);

// Wait on 1..64 ntsync fds.
// timeout_ns: absolute CLOCK_MONOTONIC nanoseconds, UINT64_MAX for infinite, 0 for poll.
// alert_fd: optional ntsync event fd (0 = none) that interrupts the wait (returns index == count).
// Returns:
//   0  -> acquired (or alert_fd triggered if out_index == count)
//   1  -> abandoned mutex acquired (out_index set)
//   2  -> timed out
//   3  -> interrupted (EINTR)
//  -1  -> error (caller should fall back)
int wait(const u32* fds, u32 count, bool all, u32 owner_tid, u64 timeout_ns, u32 alert_fd, u32& out_index);

// Non-blocking atomic acquire of a single ntsync object (timeout = 0).
// Returns 0 (acquired), 1 (abandoned), or 2 (not signaled / error).
int try_acquire(int fd, u32 owner_tid);

}  // namespace pn::ntsync
