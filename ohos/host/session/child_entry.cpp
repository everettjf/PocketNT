#include "windows_root.hpp"
#include "spawn.hpp"

#include <AbilityKit/native_child_process.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

int pocketnt_main(int argc, char** argv, bool worker);
int pntsetup_main(int argc, char** argv);

namespace {
std::string field(const std::string& data, size_t& offset)
{
    if (offset >= data.size()) return {};
    const size_t end = data.find('\n', offset);
    std::string value = data.substr(offset, end == std::string::npos ? end : end - offset);
    offset = end == std::string::npos ? data.size() : end + 1;
    return value;
}

void redirect(const std::string& log)
{
    const int fd = open(log.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0 || dup2(fd, STDOUT_FILENO) < 0 || dup2(fd, STDERR_FILENO) < 0) _exit(2);
    close(fd);
}

std::vector<char*> arguments(std::vector<std::string>& strings)
{
    std::vector<char*> args;
    for (std::string& value : strings) args.push_back(value.data());
    args.push_back(nullptr);
    return args;
}

bool directory(const std::string& path)
{
    struct stat st{};
    return !path.empty() && path[0] == '/' && path.find('=') == std::string::npos &&
           lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && access(path.c_str(), R_OK | X_OK) == 0;
}

bool trace_enabled(const std::string& home, const char* name, bool default_enabled = false)
{
    const int fd = open((home + '/' + name).c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return errno == ENOENT && default_enabled;
    char value = 0;
    const auto bytes = read(fd, &value, sizeof(value));
    close(fd);
    if (bytes == 0) return default_enabled;
    return bytes == 1 && value == '1';
}

void move_missing_components(const std::filesystem::path& from, const std::filesystem::path& to)
{
    namespace fs = std::filesystem;
    const auto source = fs::symlink_status(from);
    const auto target = fs::symlink_status(to);
    if (fs::is_regular_file(source) && fs::is_regular_file(target)) return;
    if ((!fs::is_regular_file(source) && !fs::is_directory(source)) ||
        (fs::exists(target) && !(fs::is_directory(source) && fs::is_directory(target))))
        throw std::runtime_error("unexpected file type while adding WOW64 components");
    if (!fs::exists(target)) {
        fs::rename(from, to);
        return;
    }
    std::vector<fs::path> children;
    for (const auto& entry : fs::directory_iterator(from)) children.push_back(entry.path());
    for (const auto& child : children) move_missing_components(child, to / child.filename());
}

bool activate_x86(const std::string& staged, const std::string& root)
{
    namespace fs = std::filesystem;
    constexpr char loader[] = "Windows/SysWOW64/ntdll.dll";
    const fs::path source(staged), target(root);
    try {
        fs::rename(source / loader, source / "ntdll.dll");
        for (const char* top : {"Windows", "Program Files (x86)"})
            if (fs::exists(source / top)) move_missing_components(source / top, target / top);
        // The runtime uses the loader to detect WOW64. Publish it once all
        // other files have been installed so a retry can finish a partial merge.
        fs::rename(source / "ntdll.dll", target / loader);
        return true;
    } catch (const std::exception& error) {
        dprintf(STDERR_FILENO, "Could not install 32-bit components: %s\n", error.what());
        return false;
    }
}

#ifdef WITH_GUEST_TESTS
pid_t test_process = 0;  // The process running a guest test's kernel, for __wrap__exit.
#endif

// What the kernel reads about the host, from the trace.* switches in the app's directory. The desktop session and the
// guest tests (PntOhosTest) run with the same settings, so the tests see what the shipping configuration does.
void kernel_environment(const std::string& home)
{
    setenv("POCKETNT_TEXTURE_DIR", home.c_str(), 1);
    if (trace_enabled(home, "trace.latency")) {
        setenv("POCKETNT_LOGTIME", "1", 1);
        setenv("POCKETNT_SLOW", "150", 1);
        setenv("POCKETNT_COUNT", "5", 1);
    }
    if (trace_enabled(home, "trace.explorer"))
        setenv("POCKETNT_EXPLORER_TRACE_DIR", home.c_str(), 1);
    if (trace_enabled(home, "trace.win32k-direct", true))
        setenv("POCKETNT_WIN32K_DIRECT", "1", 1);
    if (trace_enabled(home, "trace.nt-direct", true))
        setenv("POCKETNT_NT_DIRECT", "1", 1);
    if (trace_enabled(home, "trace.native-direct", true))
        setenv("POCKETNT_NATIVE_DIRECT", "1", 1);
    if (!trace_enabled(home, "trace.dir-batch", true))
        setenv("POCKETNT_READDIR_COMPAT", "1", 1);
    if (!trace_enabled(home, "trace.anonymous-image-reads", true))
        setenv("POCKETNT_COMPAT_IMAGE_READS", "1", 1);
    if (trace_enabled(home, "trace.message-wakeups"))
        setenv("POCKETNT_WAKE_ALL_MESSAGE_WAITS", "1", 1);
    if (trace_enabled(home, "trace.breakpoint-traps"))
        setenv("POCKETNT_BREAKPOINT_SYSCALL_TRAP", "1", 1);
    if (trace_enabled(home, "trace.shared-images"))
        setenv("POCKETNT_SHARED_IMAGES", "1", 1);
    if (trace_enabled(home, "trace.image-templates", true)) {
        setenv("POCKETNT_INHERITED_IMAGES", "1", 1);
        if (trace_enabled(home, "trace.image-template-sync", true))
            setenv("POCKETNT_SYNC_IMAGE_TEMPLATES", "1", 1);
        if (trace_enabled(home, "trace.inplace-image-templates", true))
            setenv("POCKETNT_INPLACE_IMAGE_TEMPLATES", "1", 1);
    }
    if (trace_enabled(home, "trace.startup")) {
        setenv("POCKETNT_EXPLORER_STARTUP", "1", 1);
        setenv("POCKETNT_LOGTIME", "1", 1);
        if (trace_enabled(home, "trace.startup-services"))
            setenv("POCKETNT_EXPLORER_STARTUP_SERVICES", "1", 1);
    }
}
}

extern "C" __attribute__((visibility("default"))) void PntOhosSession(NativeChildProcess_Args args)
{
    const std::string params = args.entryParams ? args.entryParams : "";
    size_t at = 0;
    const auto home = field(params, at);
    const auto socket = field(params, at);
    const auto zone = field(params, at);
    const auto download = field(params, at);
    const auto shared = field(params, at);
    const auto dpi = field(params, at);
    if (home.empty() || socket.empty()) _exit(2);

    const std::string log = home + "/session.log";
    redirect(log);
    const bool graphics = args.fdList.head && pn::set_gpu_launcher(args.fdList.head->fd);
    setenv("POCKETNT_GPU", graphics ? "1" : "0", 1);
    setenv("POCKETNT_LOG_LIMIT", "2000000", 1);
    if (!zone.empty()) setenv("TZ", zone.c_str(), 1);
    if (!dpi.empty()) setenv("POCKETNT_DPI", dpi.c_str(), 1);
    kernel_environment(home);
    const bool trace = trace_enabled(home, "trace.verbose");
    std::vector<std::string> command = {"pocketnt", "--root", windows_root(home), "--log", log,
                                        trace ? "-vv" : "-v", "--session", socket};
    command.insert(command.end(), {"--drive", "D=" + (directory(download) ? download : home + "/exchange") + "=Download"});
    if (shared == home + "/shared-drive" && directory(shared)) {
        if (FILE* label = std::fopen((shared + "/label").c_str(), "w")) {
            std::fputs("Shared\n", label);
            std::fclose(label);
        }
        command.insert(command.end(), {"--card", "E=" + shared});
    } else if (directory(shared)) command.insert(command.end(), {"--drive", "E=" + shared + "=Shared"});
    else if (!shared.empty()) dprintf(STDERR_FILENO, "Could not access the folder for E:.\n");
    auto argv = arguments(command);
    _exit(pocketnt_main(static_cast<int>(command.size()), argv.data(), false));
}

extern "C" __attribute__((visibility("default"))) void PntOhosInstall(NativeChildProcess_Args args)
{
    const std::string params = args.entryParams ? args.entryParams : "";
    size_t at = 0;
    const auto home = field(params, at);
    const auto edition = field(params, at);
    const bool add_x86 = field(params, at) == "1";
    const bool reinstall = field(params, at) == "1";
    if (home.empty() || edition.empty() || !args.fdList.head) _exit(2);

    const int lock = open((home + "/install.lock").c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) _exit(1);
    redirect(home + "/install.log");
    const int image = args.fdList.head->fd;
    if (dup2(image, STDIN_FILENO) < 0) _exit(2);
    if (image != STDIN_FILENO) close(image);
    const auto root = windows_root(home);
    const std::string staged = home + (add_x86 ? "/x86.importing" : "/rootfs.importing");
    std::error_code ec;
    std::filesystem::remove_all(staged, ec);
    if (ec) {
        dprintf(STDERR_FILENO, "Could not clean up the previous installation.\n");
        _exit(1);
    }
    if (add_x86 && (!std::filesystem::is_regular_file(root + "/Windows/System32/xtajit.dll", ec) ||
                    std::filesystem::exists(root + "/Windows/SysWOW64/ntdll.dll", ec))) {
        dprintf(STDERR_FILENO, "This installation lacks the x86 translator or already has 32-bit components.\n");
        _exit(1);
    }
    std::vector<std::string> command = {"pntsetup", add_x86 ? "add" : "install", "-", edition, staged};
    if (add_x86) command.insert(command.end(), {"x86", root});
    else command.push_back("--edge");
    auto argv = arguments(command);
    const int status = pntsetup_main(static_cast<int>(command.size()), argv.data());
    fflush(stdout);
    if (status == 0 && add_x86) {
        const bool activated = activate_x86(staged, root);
        std::filesystem::remove_all(staged, ec);
        _exit(activated ? 0 : 1);
    }
    if (status == 0) {
        if (!std::filesystem::is_regular_file(staged + "/Windows/System32/ntdll.dll", ec)) {
            dprintf(STDERR_FILENO, "The image does not contain Windows/System32/ntdll.dll.\n");
        } else {
            const auto activation = activate_windows_root(home, staged, reinstall);
            if (activation != WindowsActivation::Failed) {
                dprintf(STDOUT_FILENO, "Windows is ready.\n");
                if (activation == WindowsActivation::CleanupPending)
                    dprintf(STDERR_FILENO, "Could not finish removing the previous C: drive.\n");
                _exit(0);
            }
            dprintf(STDERR_FILENO, "Could not enable the Windows installation.\n");
        }
    }
    std::filesystem::remove_all(staged, ec);
    _exit(1);
}

extern "C" __attribute__((visibility("default"))) void PntOhosInspectImage(NativeChildProcess_Args args)
{
    const std::string home = args.entryParams ? args.entryParams : "";
    if (home.empty() || !args.fdList.head) _exit(2);
    redirect(home + "/image-editions.log");
    const int image = args.fdList.head->fd;
    if (dup2(image, STDIN_FILENO) < 0) _exit(2);
    if (image != STDIN_FILENO) close(image);
    std::vector<std::string> command = {"pntsetup", "list", "-"};
    auto argv = arguments(command);
    const int status = pntsetup_main(static_cast<int>(command.size()), argv.data());
    fflush(stdout);
    _exit(status);
}

#ifdef WITH_GUEST_TESTS
// Run the shared guest tests on a disposable Windows root. The desktop never opens this root.
extern "C" __attribute__((visibility("default"))) void PntOhosTest(NativeChildProcess_Args args)
{
    const std::string params = args.entryParams ? args.entryParams : "";
    size_t at = 0;
    const auto home = field(params, at);
    const auto id = field(params, at);
    const auto action = field(params, at);
    const auto name = field(params, at);
    const auto settings = field(params, at);
    if (home.empty() || id.empty()) _exit(2);
    std::error_code ec;
    std::filesystem::create_directories(home + "/test", ec);
    redirect(home + "/test/" + id + ".out");
    setvbuf(stdout, nullptr, _IONBF, 0);
    test_process = getpid();

    namespace fs = std::filesystem;
    const std::string root = home + "/guest-test-root";
    if (action == "prepare" || action == "prepare-check") {
        if (fs::exists(fs::symlink_status(root, ec))) {
            dprintf(STDERR_FILENO, "[test error] The guest fixture is already installed\n");
            _exit(2);
        }
        if (action == "prepare-check") _exit(0);
        const auto image = home + "/guest-test.esd";
        const auto staged = root + ".importing";
        fs::remove_all(staged, ec);
        if (ec) _exit(2);
        std::vector<std::string> command = {"pntsetup", "install", image, "auto", staged};
        auto argv = arguments(command);
        const int status = pntsetup_main(static_cast<int>(command.size()), argv.data());
        if (status != 0) _exit(status);
        fs::rename(staged, root, ec);
        if (ec) _exit(2);
        fs::remove(image, ec);
        _exit(0);
    }
    if (!directory(root) || !fs::is_regular_file(root + "/Windows/System32/ntdll.dll", ec)) {
        dprintf(STDERR_FILENO, "[test error] Install the guest fixture with ohos/test_device.sh --prepare IMAGE\n");
        _exit(2);
    }
    if (action == "reset") {
        fs::remove_all(root + "/t", ec);
        _exit(ec ? 2 : 0);
    }
    const bool graphics = action == "run-gpu" || action == "gpu-no-transcode";
    if ((action != "run" && !graphics) || name.empty() ||
        name.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_") != std::string::npos)
        _exit(2);

    constexpr std::string_view allowed[] = {
        "TZ", "POCKETNT_OLD_LINUX", "POCKETNT_OLD_CPU", "POCKETNT_UNTRAPPED", "POCKETNT_DPI", "POCKETNT_SCREEN_SIZE",
        "POCKETNT_KEYBOARD", "POCKETNT_KEYBOARD_EXTRA", "POCKETNT_CTRL_SHIFT_LAYOUT", "POCKETNT_VERSION"};
    bool trace = false;
    for (size_t start = settings.find_first_not_of('\t'); start != std::string::npos;) {
        const size_t end = settings.find('\t', start);
        const auto pair = settings.substr(start, end == std::string::npos ? end : end - start);
        const auto equal = pair.find('=');
        if (equal == std::string::npos) _exit(2);
        const auto key = pair.substr(0, equal);
        const auto value = pair.substr(equal + 1);
        if (key == "POCKETNT_TEST_TRACE") {
            trace = value == "1";
        } else if (key == "POCKETNT_INPUT") {
            if (value != "input.txt" && value != "net.in" && value != "pad.in" && value != "live_dpi.in" &&
                value != "bar.in" && value != "keypoll.in" && value != "startscale.in" &&
                value != "bartip.in" && value != "turn.in" && value != "wallpaper.in") _exit(2);
            const auto input = root + "/t/" + value;
            const int fd = open(input.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (fd < 0) _exit(2);
            close(fd);
            setenv(key.c_str(), input.c_str(), 1);
        } else if (key == "POCKETNT_CRASHES") {
            if (value != "crashes.txt") _exit(2);
            const auto crashes = root + "/t/crashes.txt";
            if (unlink(crashes.c_str()) != 0 && errno != ENOENT) _exit(2);
            setenv(key.c_str(), crashes.c_str(), 1);
        } else if (key == "POCKETNT_CGROUP") {
            if (value != "limits") _exit(2);
            const auto group = root + "/t/limits";
            if (!directory(group)) _exit(2);
            setenv(key.c_str(), group.c_str(), 1);
        } else {
            bool recognized = false;
            for (const auto allowed_key : allowed) recognized |= key == allowed_key;
            if (!recognized) {
                dprintf(STDERR_FILENO, "[test error] Unknown test setting: %s\n", key.c_str());
                _exit(2);
            }
            setenv(key.c_str(), value.c_str(), 1);
        }
        start = end == std::string::npos ? end : settings.find_first_not_of('\t', end);
    }
    const timespec fixed[2]{{1768435200, 0}, {1768435200, 0}};  // 2026-01-15 00:00 UTC
    if (utimensat(AT_FDCWD, (root + "/t/_helper.cmd").c_str(), fixed, 0) != 0) _exit(2);
    if (graphics && (!args.fdList.head || !pn::set_gpu_launcher(args.fdList.head->fd))) {
        dprintf(STDERR_FILENO, "[test error] Could not attach the HarmonyOS graphics launcher\n");
        _exit(2);
    }
    setenv("POCKETNT_GPU", graphics ? "1" : "0", 1);
    setenv("POCKETNT_LOG_LIMIT", "2000000", 1);
    kernel_environment(home);

    std::vector<std::string> command = {"pocketnt", "--root", root};
    // Driver diagnostics must not be compared with what the Windows program prints.
    if (graphics || trace) command.insert(command.end(), {"--log", home + "/test/" + id + ".log"});
    if (trace) command.push_back("-v");
    command.insert(command.end(), {"cmd.exe", "/c", "C:\\t\\" + name + ".cmd"});
    auto argv = arguments(command);
    _exit(pocketnt_main(static_cast<int>(command.size()), argv.data(), false));
}

// The kernel ends a program's run with _exit of the program's status (kernel/src/trap.cpp), so the test's last line is
// written from here, and only by the process that runs the kernel: the Windows processes it forks end the same way,
// but on the same file only the kernel's exit says how the test went.
extern "C" void __real__exit(int status);
extern "C" void __wrap__exit(int status)
{
    if (test_process && test_process == getpid()) {
        dprintf(STDOUT_FILENO, "[exit %d]\n", status);
    }
    __real__exit(status);
}
#endif
