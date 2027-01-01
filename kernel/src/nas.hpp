#pragma once
#include <string>
#include <cstdint>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>

namespace pn {
inline const std::string& nas_root() {
    static const char* path = getenv("POCKETNT_NAS");
    static const std::string root = path ? path : "";
    return root;
}
inline bool on_nas(const std::string& path) {
    const auto& r = nas_root();
    return !r.empty() && path.compare(0, r.size(), r) == 0 &&
           (path.size() == r.size() || path[r.size()] == '/');
}
inline bool nas_online() { return access((nas_root() + ".sock").c_str(), F_OK) == 0; }

// A mapping is published only after the encrypted tree connection succeeds.
inline std::string nas_mapping() {
    if (nas_root().empty() || !nas_online()) return {};
    int fd = open((nas_root()+".map").c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return {};
    char line[1536];
    ssize_t n = read(fd,line,sizeof line);
    close(fd);
    return n > 5 ? std::string(line,n) : std::string();
}
inline char16_t nas_letter() {
    auto m = nas_mapping();
    return m.empty() ? 0 : m[0];
}

// The app owns a single SMB connection shared by all guest processes.
// L populates a directory, R reads a range, F fills a file before mmap.
inline ssize_t nas_request(const std::string& path, char op, void* data = nullptr, size_t len = 0, uint64_t at = 0) {
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    const auto socket_path = nas_root() + ".sock";
    if (socket_path.size() >= sizeof addr.sun_path) return -1;
    memcpy(addr.sun_path, socket_path.c_str(), socket_path.size() + 1);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct Close { int fd; ~Close() { close(fd); } } guard{fd};
    timeval timeout{45, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr)) return -1;
    std::string msg = op + std::to_string(at) + " " + std::to_string(len) + " " +
                      path.substr(nas_root().size());
    int32_t n;
    if (send(fd, msg.c_str(), msg.size()+1, MSG_NOSIGNAL) != ssize_t(msg.size()+1) ||
        recv(fd, &n, sizeof n, MSG_WAITALL) != sizeof n || n < 0 || size_t(n) > len ||
        (n && recv(fd, data, n, MSG_WAITALL) != n)) return errno = EIO, -1;
    return n;
}
}
