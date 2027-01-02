#pragma once

#include <poll.h>
#include <sys/types.h>
#include <unistd.h>

#include <cstdint>
#include <mutex>

namespace pn::ke {

enum class RecvStatus {
    Ok,
    PeerClosedEmpty,  // peer closed/reset before sending any reply byte (safe to retry)
    Timeout,          // SO_RCVTIMEO fired (EAGAIN/EWOULDBLOCK); peer may have executed the request
    Error,            // partial reply or other I/O error; do not retry
};

// Bounded process-wide pool of persistent AF_UNIX client sockets.
// Shared across all threads so FD usage stays bounded even with hundreds of threads.
class PeerPool {
public:
    static constexpr size_t kCap = 8;

    ~PeerPool() { clear(); }

    void clear() {
        std::lock_guard lk(mu_);
        clear_locked();
    }

    int take(int32_t pid) {
        std::lock_guard lk(mu_);
        const pid_t me = ::getpid();
        if (owner_ != me) {
            clear_locked();
            owner_ = me;
        }
        for (size_t i = count_; i > 0; --i) {
            if (entries_[i - 1].pid == pid) {
                const int fd = entries_[i - 1].fd;
                for (size_t j = i; j < count_; ++j) entries_[j - 1] = entries_[j];
                --count_;
                return fd;
            }
        }
        return -1;
    }

    void put(int32_t pid, int fd) {
        if (fd < 0) return;
        int evicted = -1;
        {
            std::lock_guard lk(mu_);
            const pid_t me = ::getpid();
            if (owner_ != me) {
                clear_locked();
                owner_ = me;
            }
            if (count_ == kCap) {
                evicted = entries_[0].fd;
                for (size_t j = 1; j < count_; ++j) entries_[j - 1] = entries_[j];
                --count_;
            }
            entries_[count_++] = {pid, fd};
        }
        if (evicted >= 0) ::close(evicted);
    }

    size_t size() const {
        std::lock_guard lk(mu_);
        return count_;
    }

private:
    struct Entry {
        int32_t pid = 0;
        int fd = -1;
    };

    void clear_locked() {
        for (size_t i = 0; i < count_; ++i)
            if (entries_[i].fd >= 0) ::close(entries_[i].fd);
        count_ = 0;
    }

    mutable std::mutex mu_;
    Entry entries_[kCap]{};
    size_t count_ = 0;
    pid_t owner_ = 0;
};

// Executes one RPC over a pooled persistent connection, retrying on a fresh connection only when:
//   - send failed on the kept connection, or
//   - recv reported PeerClosedEmpty (connection closed before a single reply byte arrived, not a timeout).
// On Timeout or Error (including partial replies), the peer may have already carried out the request,
// so the connection is closed and false is returned without retrying.
template <class ConnectFn, class SendFn, class RecvFn, class ResetOutFn>
bool rpc_roundtrip(PeerPool& pool, int32_t host_pid, ConnectFn&& connect_fn, SendFn&& send_fn, RecvFn&& recv_fn,
                   ResetOutFn&& reset_out) {
    int fd = pool.take(host_pid);
    if (fd >= 0) {
        pollfd p{fd, POLLIN, 0};
        if (::poll(&p, 1, 0) > 0 && (p.revents & (POLLHUP | POLLERR | POLLNVAL | POLLIN))) {
            ::close(fd);
            fd = -1;
        }
    }
    if (fd >= 0) {
        if (send_fn(fd)) {
            const RecvStatus rs = recv_fn(fd);
            if (rs == RecvStatus::Ok) {
                pool.put(host_pid, fd);
                return true;
            }
            ::close(fd);
            reset_out();
            if (rs != RecvStatus::PeerClosedEmpty) return false;
        } else {
            ::close(fd);
            reset_out();
        }
    }
    fd = connect_fn();
    if (fd < 0) return false;
    const bool ok = send_fn(fd) && recv_fn(fd) == RecvStatus::Ok;
    if (ok) pool.put(host_pid, fd);
    else {
        ::close(fd);
        reset_out();
    }
    return ok;
}

}  // namespace pn::ke
