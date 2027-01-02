#pragma once

#include <sys/stat.h>

#ifdef __linux__
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstdint>
#include <mutex>
#include <unordered_map>

#ifndef FS_CASEFOLD_FL
#define FS_CASEFOLD_FL 0x40000000
#endif
#endif

namespace pn {

// Per-directory cache of Linux FS_CASEFOLD_FL (f2fs/ext4 case-insensitive lookup).
// Keyed by (st_dev, st_ino) and validated against st_ctim so a non-casefold folder
// moved into a casefold tree, or an empty folder whose flag is toggled, is never
// misclassified as casefold.
class CasefoldCache {
public:
    bool is_casefold(const char* path, const struct stat& sb) {
#ifdef __linux__
        if (!S_ISDIR(sb.st_mode)) return false;
        const Key key{static_cast<uint64_t>(sb.st_dev), static_cast<uint64_t>(sb.st_ino)};
        {
            std::lock_guard lk(mu_);
            auto it = entries_.find(key);
            if (it != entries_.end() &&
                it->second.ctim_sec == sb.st_ctim.tv_sec &&
                it->second.ctim_nsec == sb.st_ctim.tv_nsec) {
                return it->second.casefold;
            }
        }
        bool cf = false;
        int fd = ::open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd >= 0) {
            int flags = 0;
            cf = (::ioctl(fd, FS_IOC_GETFLAGS, &flags) == 0) && ((flags & FS_CASEFOLD_FL) != 0);
            ::close(fd);
        }
        {
            std::lock_guard lk(mu_);
            if (entries_.size() > 2048) entries_.clear();
            entries_[key] = Entry{sb.st_ctim.tv_sec, sb.st_ctim.tv_nsec, cf};
        }
        return cf;
#else
        (void)path;
        (void)sb;
        return false;
#endif
    }

    void clear() {
#ifdef __linux__
        std::lock_guard lk(mu_);
        entries_.clear();
#endif
    }

private:
#ifdef __linux__
    struct Key {
        uint64_t dev;
        uint64_t ino;
        bool operator==(const Key& o) const { return dev == o.dev && ino == o.ino; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const {
            return std::hash<uint64_t>{}(k.dev) ^ (std::hash<uint64_t>{}(k.ino) * 0x9e3779b97f4a7c15ULL);
        }
    };
    struct Entry {
        time_t ctim_sec;
        long ctim_nsec;
        bool casefold;
    };
    std::mutex mu_;
    std::unordered_map<Key, Entry, KeyHash> entries_;
#endif
};

}  // namespace pn
