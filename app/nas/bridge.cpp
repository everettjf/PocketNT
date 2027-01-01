// Standalone Android process. Only the app can reach the socket in noBackupFilesDir.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <unordered_set>
#include <vector>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>

namespace fs = std::filesystem;
using std::string;
static smb2_context* smb;
static string root;
static std::unordered_set<string> listed, filled;

static bool valid(const string& s) {
    return !s.empty() && s != "." && s != ".." && s.size() <= 255 &&
           s.find_first_of("/\\:\r\n") == string::npos;
}

// Snapshot names on first visit. Never follow a remote reparse point.
static bool list(const string& path) {
    if (listed.count(path)) return true;
    auto dir = smb2_opendir(smb, path.c_str());
    if (!dir) return false;
    bool ok = true;
    while (auto e = smb2_readdir(smb, dir)) {
        if (!e->name || !valid(e->name) || (e->st.smb2_attributes & 0x400)) continue;
        string file = root + "/" + (path.empty() ? "" : path + "/") + e->name;
        if (e->st.smb2_type == SMB2_TYPE_DIRECTORY) {
            if (mkdir(file.c_str(), 0700) && errno != EEXIST) ok = false;
        } else if (e->st.smb2_type == SMB2_TYPE_FILE) {
            int fd = open(file.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
            if (fd < 0) {
                if (errno != EEXIST) ok = false;
                continue;
            }
            if (ftruncate(fd, e->st.smb2_size)) { unlink(file.c_str()); ok = false; }
            timespec times[2] = {{0, UTIME_OMIT}, {time_t(e->st.smb2_mtime), long(e->st.smb2_mtime_nsec)}};
            futimens(fd, times);
            close(fd);
        }
    }
    smb2_closedir(smb, dir);
    if (ok) listed.insert(path);
    return ok;
}

static int request(const char* msg, std::vector<uint8_t>& bytes) {
    unsigned long long at, count;
    int pos = 0;
    if (sscanf(msg + 1, "%llu %llu%n", &at, &count, &pos) != 2 || msg[1+pos] != ' ') return -1;
    string path(msg + pos + 2);
    if (!path.empty()) {
        if (path.front() != '/') return -1;
        path.erase(0, 1);
        for (const auto& part : fs::path(path)) if (!valid(part.string())) return -1;
    }
    if (*msg == 'S') {
        using namespace std::chrono;
        static steady_clock::time_point expires{};
        static uint64_t sizes[2];
        if (steady_clock::now() >= expires) {
            struct smb2_statvfs space{};
            if (smb2_statvfs(smb, "", &space) || !space.f_frsize ||
                space.f_blocks > UINT64_MAX / space.f_frsize || space.f_bavail > space.f_blocks) return -1;
            sizes[0] = space.f_blocks * space.f_frsize;
            sizes[1] = space.f_bavail * space.f_frsize;
            expires = steady_clock::now() + seconds(10);
        }
        bytes.resize(sizeof sizes);
        memcpy(bytes.data(), sizes, sizeof sizes);
        return sizeof sizes;
    }
    if (*msg == 'L') return list(path) ? 0 : -1;
    if (*msg != 'F' && *msg != 'R') return -1;
    bool fill = *msg == 'F';
    if (fill && filled.count(path)) return 0;
    string file = root + "/" + path;
    struct stat st{};
    if (lstat(file.c_str(), &st) || !S_ISREG(st.st_mode)) return -1;
    if (fill) {
        at = 0;
        count = st.st_size;
        if (count > 512ull * 1024 * 1024) return -1;
    } else if (at >= uint64_t(st.st_size) || !count) return 0;
    else count = std::min({count, st.st_size - at, 16ull * 1024 * 1024});
    auto fh = smb2_open(smb, path.c_str(), O_RDONLY);
    if (!fh) return -1;
    int fd = fill ? open(file.c_str(), O_WRONLY | O_NOFOLLOW) : -1;
    bytes.resize(fill ? 65536 : count);
    size_t done = 0;
    while (done < count) {
        auto block = std::min<uint64_t>(count - done, std::min<uint32_t>(65536, smb2_get_max_read_size(smb)));
        int n = smb2_pread(smb, fh, bytes.data() + (fill ? 0 : done), block, at + done);
        if (n <= 0 || (fill && pwrite(fd, bytes.data(), n, done) != n)) break;
        done += n;
    }
    smb2_close(smb, fh);
    if (fd >= 0) {
        timespec times[2] = {{0, UTIME_OMIT}, st.st_mtim};
        futimens(fd, times);
        close(fd);
    }
    if (done != count) return -1;
    if (fill) filled.insert(path);
    return fill ? 0 : int(done);
}

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    signal(SIGPIPE, SIG_IGN);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    root = argv[1];
    string server, share, user, pass;
    if (!getline(std::cin, server) || !getline(std::cin, share) ||
        !getline(std::cin, user) || !getline(std::cin, pass) || !valid(share)) return 1;
    smb = smb2_init_context();
    if (!smb) return 1;
    smb2_set_timeout(smb, 15);
    smb2_set_version(smb, SMB2_VERSION_ANY3);
    smb2_set_seal(smb, 1);
    smb2_set_user(smb, user.c_str());
    smb2_set_password(smb, pass.c_str());
    memset(pass.data(), 0, pass.size());
    if (smb2_connect_share(smb, server.c_str(), share.c_str(), user.c_str())) {
        printf("SMB3 0x%08x\n", unsigned(smb2_get_nterror(smb)));
        return 2;
    }
    if (!list("")) { puts("Cannot list share"); return 3; }
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (root.size() + 5 >= sizeof addr.sun_path) return 4;
    strcpy(addr.sun_path, (root + ".sock").c_str());
    int sock = socket(AF_UNIX, SOCK_STREAM, 0);
    if (bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof addr) || listen(sock, 32)) return 5;
    puts("OK");
    fflush(stdout);
    for (;;) {
        int fd = accept(sock, nullptr, nullptr);
        if (fd < 0) break;
        timeval timeout{5, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
        char msg[4096]{};
        size_t n = 0;
        while (n < sizeof msg && read(fd, msg+n, 1) == 1 && msg[n]) ++n;
        std::vector<uint8_t> bytes;
        int32_t size = n && n < sizeof msg && !msg[n] ? request(msg, bytes) : -1;
        if (write(fd, &size, sizeof size) == sizeof size && size > 0) {
            for (int off = 0; off < size;) {
                auto sent = write(fd, bytes.data() + off, size - off);
                if (sent <= 0) break;
                off += sent;
            }
        }
        close(fd);
    }
    return 0;
}
