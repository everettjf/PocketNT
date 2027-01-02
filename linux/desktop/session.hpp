// The connection to a Windows that runs (kernel/src/win32k/host.cpp), and its process.
#pragma once
#include <SDL3/SDL.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using Lines = std::vector<std::string>;

struct Picture {
    unsigned char* memory = nullptr;
    size_t size = 0;
    int w = 0, h = 0, stride = 0, start = 0;
};

inline Uint32 g_event;  // code: see kinds; data1: what comes with it, to be deleted
enum Kind { kLine, kFrame, kEnded };
inline void post(Kind kind, int which, void* what) {
    SDL_Event e{};
    e.type = g_event, e.user.code = kind, e.user.windowID = static_cast<Uint32>(which), e.user.data1 = what;
    SDL_PushEvent(&e);
}

struct Session {
    static inline int count = 0;
    int number = 0, fd = -1;
    std::string name;
    pid_t kernel = -1;

    // The kernel's process, and a thread that hears it.
    bool begin(const std::string& home, const std::string& root, const std::string& log, int dpi) {
        number = ++count;
        name = "pocketnt.desktop." + std::to_string(getpid()) + "." + std::to_string(number);
        const std::string program = home + "/pocketnt", scale = std::to_string(dpi);
        const pid_t parent = getpid();
        kernel = fork();
        if (kernel < 0) return false;
        if (kernel == 0) {
            prctl(PR_SET_PDEATHSIG, SIGTERM);
            if (getppid() != parent) _exit(1);
            setpgid(0, 0);  // Ctrl+C in the terminal is for this program, which then ends Windows
            setenv("POCKETNT_DPI", scale.c_str(), 1);
            setenv("POCKETNT_DESKTOP_HOST", "1", 1);  // it shows icons of the tray, notifications and files
            dup2(open("/dev/null", O_RDONLY), 0);
            std::vector<const char*> v{program.c_str(), "--root", root.c_str(), "--no-console", "--log", log.c_str(), "--session", name.c_str()};
            if (getenv("POCKETNT_VERBOSE")) v.push_back("-v");
            v.push_back(nullptr);
            execv(v[0], const_cast<char**>(v.data()));
            _exit(127);
        }
        for (int i = 0; i < 3000 && fd < 0; ++i) {
            if (reach()) break;
            if (waitpid(kernel, nullptr, WNOHANG) == kernel) return kernel = -1, false;
            usleep(10000);
        }
        return fd >= 0;
    }
    // One more connection to the same Windows, with a number of its own.
    bool join(const Session& s) {
        number = ++count, name = s.name;
        return reach();
    }

    void send(const std::string& line) const {
        const std::string s = line + "\n";
        for (size_t at = 0; fd >= 0 && at < s.size();) {
            const ssize_t n = ::send(fd, s.data() + at, s.size() - at, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return;
            at += static_cast<size_t>(n);
        }
    }
    void run(const Lines& program) const {
        std::string s = "r";
        for (auto& p : program) s += "\t" + p;
        send(s);
    }
    void end() {
        if (fd >= 0) shutdown(fd, SHUT_RDWR), close(fd), fd = -1;
        if (kernel <= 0) return;
        kill(kernel, SIGTERM);
        for (int i = 0; i < 300 && waitpid(kernel, nullptr, WNOHANG) == 0; ++i) usleep(10000);
        if (kill(kernel, 0) == 0) kill(kernel, SIGKILL), waitpid(kernel, nullptr, 0);
        kernel = -1;
    }

private:
    bool reach() {
        sockaddr_un a{};
        a.sun_family = AF_UNIX;
        name.copy(a.sun_path + 1, sizeof a.sun_path - 2);
        fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (connect(fd, reinterpret_cast<sockaddr*>(&a), static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + name.size())) != 0) return close(fd), fd = -1, false;
        std::thread([fd = fd, number = number] { follow(fd, number); }).detach();
        return true;
    }
    static void follow(int fd, int number) {
        std::string line;
        int memory = -1;
        std::vector<char> room(1 << 16);
        char* const b = room.data();
        for (;;) {
            alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))];
            iovec io{b, room.size()};
            msghdr m{};
            m.msg_iov = &io, m.msg_iovlen = 1, m.msg_control = control, m.msg_controllen = sizeof control;
            const ssize_t n = recvmsg(fd, &m, MSG_CMSG_CLOEXEC);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            if (const cmsghdr* c = CMSG_FIRSTHDR(&m); c && c->cmsg_type == SCM_RIGHTS) {
                if (memory >= 0) close(memory);
                std::memcpy(&memory, CMSG_DATA(c), sizeof memory);
            }
            for (const char *p = b, *end = b + n; p < end;) {
                const char* e = static_cast<const char*>(std::memchr(p, '\n', static_cast<size_t>(end - p)));
                line.append(p, e ? e : end);
                if (!e) break;
                p = e + 1;
                Picture q;
                if (std::sscanf(line.c_str(), "f %d %d %d %d", &q.w, &q.h, &q.stride, &q.start) == 4 && memory >= 0) {
                    struct stat st{};
                    fstat(memory, &st);
                    q.size = static_cast<size_t>(st.st_size);
                    void* at = q.size ? mmap(nullptr, q.size, PROT_READ, MAP_SHARED, memory, 0) : MAP_FAILED;
                    if (at != MAP_FAILED) q.memory = static_cast<unsigned char*>(at), post(kFrame, number, new Picture(q));
                } else post(kLine, number, new std::string(std::move(line)));
                line.clear();
            }
        }
        if (memory >= 0) close(memory);
        post(kEnded, number, nullptr);
    }
};
