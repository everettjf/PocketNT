// Standalone host regression: c++ -std=c++20 tests/host/casefold.cpp -o casefold && ./casefold
// Pass a directory path on a casefold-capable filesystem (e.g. /data/local/tmp on Android f2fs)
// as argv[1] to also exercise live FS_CASEFOLD_FL folders alongside non-casefold ones.
#include "../../kernel/src/casefold.hpp"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef __linux__
#include <linux/fs.h>
#include <sys/ioctl.h>
#ifndef FS_CASEFOLD_FL
#define FS_CASEFOLD_FL 0x40000000
#endif
#endif

static bool try_set_casefold(const std::string& dir, bool enable) {
#ifdef __linux__
    int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
    int flags = 0;
    bool ok = ::ioctl(fd, FS_IOC_GETFLAGS, &flags) == 0;
    if (ok) {
        if (enable) flags |= FS_CASEFOLD_FL;
        else flags &= ~FS_CASEFOLD_FL;
        ok = ::ioctl(fd, FS_IOC_SETFLAGS, &flags) == 0;
    }
    ::close(fd);
    return ok;
#else
    (void)dir;
    (void)enable;
    return false;
#endif
}

int main(int argc, char** argv) {
    unsigned checks = 0;
    auto check = [&](bool ok, const char* name) {
        if (!ok) {
            std::fprintf(stderr, "FAIL %s (errno=%d %s)\n", name, errno, std::strerror(errno));
            std::exit(1);
        }
        ++checks;
    };

    std::string base = argc > 1 ? argv[1] : "/tmp";
    std::string root = base + "/pnt_casefold_test_" + std::to_string(::getpid());
    check(::mkdir(root.c_str(), 0755) == 0, "mkdir root");

    pn::CasefoldCache cache;
    struct stat sb {};

    // 1. Regular file must never report casefold.
    std::string reg = root + "/plain.txt";
    int rfd = ::open(reg.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
    check(rfd >= 0, "create regular file");
    ::close(rfd);
    check(::stat(reg.c_str(), &sb) == 0, "stat regular file");
    check(!cache.is_casefold(reg.c_str(), sb), "regular file is not casefold");

    // 2. Plain directory without FS_CASEFOLD_FL.
    std::string plain_dir = root + "/plain_dir";
    check(::mkdir(plain_dir.c_str(), 0755) == 0, "mkdir plain_dir");
    check(::stat(plain_dir.c_str(), &sb) == 0, "stat plain_dir");
    check(!cache.is_casefold(plain_dir.c_str(), sb), "plain_dir is not casefold");
    check(!cache.is_casefold(plain_dir.c_str(), sb), "plain_dir cached false");

    // 3. Directory with FS_CASEFOLD_FL vs a non-casefold folder moved inside it.
    std::string cf_dir = root + "/cf_dir";
    check(::mkdir(cf_dir.c_str(), 0755) == 0, "mkdir cf_dir");
    if (try_set_casefold(cf_dir, true)) {
        check(::stat(cf_dir.c_str(), &sb) == 0, "stat cf_dir");
        check(cache.is_casefold(cf_dir.c_str(), sb), "cf_dir reports casefold");
        check(cache.is_casefold(cf_dir.c_str(), sb), "cf_dir cached true");

        // Subdirectory created inside cf_dir inherits FS_CASEFOLD_FL.
        std::string child_cf = cf_dir + "/child_cf";
        check(::mkdir(child_cf.c_str(), 0755) == 0, "mkdir child_cf");
        check(::stat(child_cf.c_str(), &sb) == 0, "stat child_cf");
        check(cache.is_casefold(child_cf.c_str(), sb), "child_cf inherits casefold");

        // Non-casefold folder moved into cf_dir does NOT have FS_CASEFOLD_FL.
        std::string moved = cf_dir + "/moved_plain";
        check(::rename(plain_dir.c_str(), moved.c_str()) == 0, "rename plain_dir into cf_dir");
        check(::stat(moved.c_str(), &sb) == 0, "stat moved_plain");
        check(!cache.is_casefold(moved.c_str(), sb), "moved_plain inside cf_dir is NOT casefold");

        // Verify a file inside moved_plain is NOT matched case-insensitively by lstat(),
        // confirming we must fall back to userspace find_entry() for moved_plain.
        std::string mixed = moved + "/MixedCase.txt";
        int mfd = ::open(mixed.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
        check(mfd >= 0, "create MixedCase.txt in moved_plain");
        ::close(mfd);
        struct stat tmp {};
        check(::lstat((moved + "/mixedcase.txt").c_str(), &tmp) != 0 && errno == ENOENT,
              "lstat misses different case in moved_plain");

        // Verify a file inside cf_dir IS matched case-insensitively by lstat().
        std::string cf_file = cf_dir + "/MixedCase.txt";
        int cfd = ::open(cf_file.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
        check(cfd >= 0, "create MixedCase.txt in cf_dir");
        ::close(cfd);
        check(::lstat((cf_dir + "/mixedcase.txt").c_str(), &tmp) == 0,
              "lstat hits different case in cf_dir");

        // Toggling FS_CASEFOLD_FL on an empty directory invalidates the cache via st_ctim.
        // Sleep past one coarse kernel timer tick (HZ=250 -> 4ms) so f2fs current_time() advances.
        std::string toggle = root + "/toggle_dir";
        check(::mkdir(toggle.c_str(), 0755) == 0, "mkdir toggle_dir");
        check(::stat(toggle.c_str(), &sb) == 0, "stat toggle_dir before");
        check(!cache.is_casefold(toggle.c_str(), sb), "toggle_dir initially false");
        ::usleep(25000);
        check(try_set_casefold(toggle, true), "enable casefold on toggle_dir");
        check(::stat(toggle.c_str(), &sb) == 0, "stat toggle_dir after enable");
        check(cache.is_casefold(toggle.c_str(), sb), "toggle_dir updated to true");
        ::usleep(25000);
        check(try_set_casefold(toggle, false), "disable casefold on toggle_dir");
        check(::stat(toggle.c_str(), &sb) == 0, "stat toggle_dir after disable");
        check(!cache.is_casefold(toggle.c_str(), sb), "toggle_dir updated back to false");

        ::unlink(mixed.c_str());
        ::unlink(cf_file.c_str());
        ::rmdir(moved.c_str());
        ::rmdir(child_cf.c_str());
        ::rmdir(toggle.c_str());
        std::printf("PASS %u casefold checks (with live FS_CASEFOLD_FL)\n", checks);
    } else {
        ::rmdir(plain_dir.c_str());
        std::printf("PASS %u casefold checks (filesystem does not support FS_CASEFOLD_FL)\n", checks);
    }

    ::rmdir(cf_dir.c_str());
    ::unlink(reg.c_str());
    ::rmdir(root.c_str());
    return 0;
}
