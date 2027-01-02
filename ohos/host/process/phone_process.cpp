#include "phone_process.hpp"

#include <AbilityKit/native_child_process.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <hilog/log.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace phone_process {
namespace {
constexpr size_t kEntryLimit = 96, kParameterLimit = 8192, kMaxFds = 3;
constexpr int kBrokerFd = 3, kInheritedFd = 300;
enum class Action : uint32_t { Start, Check, Stop };
struct Request {
    Action action;
    int pid;
    uint32_t entry_size, parameter_size;
};

std::atomic<bool> use_fork{false};
std::mutex connection_mutex;
int connection = -1;

bool watch_parent(pid_t owner)
{
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != owner) return false;
    sigset_t mask;
    sigemptyset(&mask);
    sigprocmask(SIG_SETMASK, &mask, nullptr);
    for (int number = 1; number < NSIG; ++number)
        if (number != SIGKILL && number != SIGSTOP) signal(number, SIG_DFL);
    return true;
}

bool close_inherited_descriptors()
{
    DIR* directory = opendir("/proc/self/fd");
    if (!directory) return false;
    const int own = dirfd(directory);
    while (const auto* file = readdir(directory)) {
        char* end = nullptr;
        const long fd = std::strtol(file->d_name, &end, 10);
        if (end != file->d_name && !*end && fd > kBrokerFd && fd != own && fd <= INT_MAX) close(static_cast<int>(fd));
    }
    closedir(directory);
    return true;
}

[[noreturn]] void run_worker(const std::string& entry, std::string& parameters, std::span<const int> fds)
{
    const auto separator = entry.find(':');
    if (separator == std::string::npos) _exit(127);
    const char* symbol = entry.c_str() + separator + 1;
    prctl(PR_SET_NAME, symbol, 0, 0, 0);
    auto* library = dlopen(entry.substr(0, separator).c_str(), RTLD_NOW | RTLD_LOCAL);
    auto main = library ? reinterpret_cast<void(*)(NativeChildProcess_Args)>(dlsym(library, symbol)) : nullptr;
    if (!main) {
        OH_LOG_Print(LOG_APP, LOG_ERROR, 0, "PntOhos", "Phone worker %{public}s: %{public}s", symbol, dlerror());
        _exit(127);
    }

    char input[] = "input";
    std::array<NativeChildProcess_Fd, kMaxFds> list{};
    for (size_t i = 0; i < fds.size(); ++i)
        list[i] = {input, fds[i], i + 1 < fds.size() ? &list[i + 1] : nullptr};
    main({parameters.data(), {fds.empty() ? nullptr : list.data()}});
    _exit(0);
}

int start_worker(const std::string& entry, std::string& parameters, std::span<int> fds)
{
    // The libc fork hooks can close low numbered descriptors in a child.
    for (int& fd : fds) {
        const int inherited = fcntl(fd, F_DUPFD_CLOEXEC, kInheritedFd);
        if (inherited < 0) return -errno;
        close(fd);
        fd = inherited;
    }
    const pid_t owner = getpid();
    const pid_t pid = fork();
    if (pid != 0) return pid < 0 ? -errno : pid;
    close(kBrokerFd);
    if (!watch_parent(owner)) _exit(127);
    run_worker(entry, parameters, fds);
}

[[noreturn]] void serve()
{
    for (;;) {
        pid_t child;
        do child = waitpid(-1, nullptr, WNOHANG); while (child > 0 || (child < 0 && errno == EINTR));
        pollfd control{kBrokerFd, POLLIN, 0};
        const int ready = poll(&control, 1, child == 0 ? 250 : -1);
        if (ready == 0 || (ready < 0 && errno == EINTR)) continue;
        if (ready < 0 || !(control.revents & POLLIN)) _exit(0);

        Request request{};
        std::array<char, kEntryLimit + kParameterLimit> text;
        iovec data[]{{&request, sizeof(request)}, {text.data(), text.size()}};
        alignas(cmsghdr) char ancillary[CMSG_SPACE(kMaxFds * sizeof(int))]{};
        msghdr message{};
        message.msg_iov = data;
        message.msg_iovlen = std::size(data);
        message.msg_control = ancillary;
        message.msg_controllen = sizeof(ancillary);
        const ssize_t size = recvmsg(kBrokerFd, &message, MSG_CMSG_CLOEXEC);
        if (size < 0 && errno == EINTR) continue;
        if (size <= 0) _exit(0);

        std::array<int, kMaxFds> descriptors;
        size_t count = 0;
        if (const auto* rights = CMSG_FIRSTHDR(&message);
            rights && rights->cmsg_level == SOL_SOCKET && rights->cmsg_type == SCM_RIGHTS) {
            count = (rights->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            if (count <= descriptors.size()) {
                std::memcpy(descriptors.data(), CMSG_DATA(rights), count * sizeof(int));
            } else {
                for (size_t i = 0; i < count; ++i) {
                    int fd;
                    std::memcpy(&fd, CMSG_DATA(rights) + i * sizeof(fd), sizeof(fd));
                    close(fd);
                }
                count = 0;
                message.msg_flags |= MSG_CTRUNC;
            }
        }
        std::span fds(descriptors.data(), count);
        int result = -EINVAL;
        if (!(message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) && size >= static_cast<ssize_t>(sizeof(request)) &&
            request.entry_size <= kEntryLimit && request.parameter_size <= kParameterLimit &&
            static_cast<size_t>(size) == sizeof(request) + request.entry_size + request.parameter_size) {
            if (request.action == Action::Start) {
                std::string entry(text.data(), request.entry_size);
                std::string parameters(text.data() + request.entry_size, request.parameter_size);
                result = start_worker(entry, parameters, fds);
            } else if (request.pid > 0) {
                // waitpid only reports direct children. An exited worker cannot be mistaken for a reused pid here.
                const bool alive = waitpid(request.pid, nullptr, WNOHANG) == 0;
                result = request.action == Action::Check ? alive : alive && kill(request.pid, SIGKILL) == 0;
            }
        }
        for (int fd : fds) close(fd);
        if (send(kBrokerFd, &result, sizeof(result), MSG_NOSIGNAL) != sizeof(result)) _exit(0);
    }
}

bool open_connection()
{
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets) != 0) return false;
    const timeval limit{2, 0};
    setsockopt(sockets[0], SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    const int child_socket = fcntl(sockets[1], F_DUPFD_CLOEXEC, kInheritedFd);
    close(sockets[1]);
    const pid_t owner = getpid();
    const pid_t pid = child_socket >= 0 ? fork() : -1;
    if (pid == 0) {
        if (!watch_parent(owner)) _exit(120);
        if (dup3(child_socket, kBrokerFd, O_CLOEXEC) < 0) _exit(121);
        if (!close_inherited_descriptors()) _exit(122);
        prctl(PR_SET_NAME, "pnt-phone", 0, 0, 0);
        serve();
    }
    if (child_socket >= 0) close(child_socket);
    if (pid < 0) {
        close(sockets[0]);
        return false;
    }
    connection = sockets[0];
    std::thread([pid] {
        int status = 0;
        pid_t waited;
        do waited = waitpid(pid, &status, 0); while (waited < 0 && errno == EINTR);
        if (waited == pid && status != 0)
            OH_LOG_Print(LOG_APP, LOG_ERROR, 0, "PntOhos", "Phone worker broker exited with status %{public}d", status);
    }).detach();
    return true;
}

int exchange(Action action, int pid, std::string_view entry = {}, std::string_view parameters = {}, std::span<const int> fds = {})
{
    if (entry.size() > kEntryLimit || parameters.size() > kParameterLimit || fds.size() > kMaxFds) return -EINVAL;
    std::lock_guard lock(connection_mutex);
    if (connection < 0 && (action != Action::Start || !open_connection())) return -ENOTCONN;
    Request request{action, pid, static_cast<uint32_t>(entry.size()), static_cast<uint32_t>(parameters.size())};
    iovec data[]{{&request, sizeof(request)}, {const_cast<char*>(entry.data()), entry.size()},
                 {const_cast<char*>(parameters.data()), parameters.size()}};
    alignas(cmsghdr) char ancillary[CMSG_SPACE(kMaxFds * sizeof(int))]{};
    msghdr message{};
    message.msg_iov = data;
    message.msg_iovlen = std::size(data);
    if (!fds.empty()) {
        message.msg_control = ancillary;
        message.msg_controllen = CMSG_SPACE(fds.size_bytes());
        auto* rights = CMSG_FIRSTHDR(&message);
        rights->cmsg_level = SOL_SOCKET;
        rights->cmsg_type = SCM_RIGHTS;
        rights->cmsg_len = CMSG_LEN(fds.size_bytes());
        std::memcpy(CMSG_DATA(rights), fds.data(), fds.size_bytes());
    }
    ssize_t sent, received = -1;
    int result;
    do sent = sendmsg(connection, &message, MSG_NOSIGNAL); while (sent < 0 && errno == EINTR);
    if (sent >= 0)
        do received = recv(connection, &result, sizeof(result), 0); while (received < 0 && errno == EINTR);
    if (received == sizeof(result)) return result;
    const int error = sent < 0 || received < 0 ? errno : ECONNRESET;
    close(connection);
    connection = -1;
    return -error;
}
}

void enable()
{
    std::lock_guard lock(connection_mutex);
    if (!use_fork.exchange(true)) open_connection();
}

bool enabled() { return use_fork.load(); }

int start(const char* entry, std::string_view parameters, std::span<const int> fds)
{
    return exchange(Action::Start, 0, entry, parameters, fds);
}

bool running(int pid) { return exchange(Action::Check, pid) == 1; }
bool stop(int pid) { return exchange(Action::Stop, pid) == 1; }
}
