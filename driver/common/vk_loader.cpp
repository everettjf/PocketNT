#include "vk_loader.hpp"

#include <dlfcn.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef POCKETNT_HAVE_ADRENOTOOLS
#include <adrenotools/driver.h>
#endif

namespace vkload {

#define PNT_VK_DEF(name) PFN_##name p_##name = nullptr;
PNT_VK_GLOBAL_FUNCS(PNT_VK_DEF)
PNT_VK_GLOBAL_OPT_FUNCS(PNT_VK_DEF)
PNT_VK_INSTANCE_FUNCS(PNT_VK_DEF)
PNT_VK_INSTANCE_OPT_FUNCS(PNT_VK_DEF)
PNT_VK_DEVICE_FUNCS(PNT_VK_DEF)
#undef PNT_VK_DEF

namespace {

void* g_lib = nullptr;
PFN_vkGetInstanceProcAddr g_gipa = nullptr;
VkInstance g_instance = VK_NULL_HANDLE;
bool g_custom = false;
bool g_adrenotools = false;
std::string g_label = "system";
std::string g_path;
std::string g_error;

void set_error(const std::string& msg) {
    g_error = msg;
    std::fprintf(stderr, "[vkload] %s\n", msg.c_str());
}

std::string exe_dir() {
    char buf[PATH_MAX] = {};
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return {};
    buf[n] = '\0';
    std::string path(buf);
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string{} : path.substr(0, slash + 1);
}

bool env_true(const char* name) {
    const char* v = std::getenv(name);
    return v && (std::strcmp(v, "1") == 0 || std::strcmp(v, "true") == 0 || std::strcmp(v, "yes") == 0);
}

bool try_open_system() {
    g_lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_lib) {
        g_lib = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    }
    if (!g_lib) {
        const char* e = dlerror();
        set_error(std::string("failed to open system libvulkan.so: ") + (e ? e : "unknown"));
        return false;
    }
    g_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(g_lib, "vkGetInstanceProcAddr"));
    if (!g_gipa) {
        set_error("system libvulkan.so lacks vkGetInstanceProcAddr");
        dlclose(g_lib);
        g_lib = nullptr;
        return false;
    }
    g_custom = false;
    g_adrenotools = false;
    g_label = "system";
    g_path.clear();
    return true;
}

bool try_open_custom(const std::string& full_path) {
    const size_t slash = full_path.rfind('/');
    if (slash == std::string::npos || slash + 1 >= full_path.size()) {
        set_error("custom Vulkan driver path must include a directory and filename: " + full_path);
        return false;
    }
    struct stat st{};
    if (stat(full_path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
        set_error("custom Vulkan driver not readable (" + full_path + "): " + std::strerror(errno));
        return false;
    }
    const std::string dir = full_path.substr(0, slash + 1);  // adrenotools requires trailing '/'
    const std::string name = full_path.substr(slash + 1);
    const char* hook_env = std::getenv("POCKETNT_GPU_HOOK_DIR");
    std::string hook_dir = (hook_env && *hook_env) ? std::string(hook_env) : exe_dir();
    if (!hook_dir.empty() && hook_dir.back() != '/') hook_dir.push_back('/');
    const char* tmp_env = std::getenv("POCKETNT_GPU_TMP_DIR");
    const char* tmp_dir = (tmp_env && *tmp_env) ? tmp_env : std::getenv("TMPDIR");

#ifdef POCKETNT_HAVE_ADRENOTOOLS
    if (!hook_dir.empty()) {
        struct stat hst{};
        const std::string main_hook = hook_dir + "libmain_hook.so";
        const std::string impl_hook = hook_dir + "libhook_impl.so";
        if (stat(main_hook.c_str(), &hst) == 0 && stat(impl_hook.c_str(), &hst) == 0) {
            void* handle = adrenotools_open_libvulkan(
                RTLD_NOW | RTLD_LOCAL,
                ADRENOTOOLS_DRIVER_CUSTOM,
                tmp_dir,
                hook_dir.c_str(),
                dir.c_str(),
                name.c_str(),
                nullptr,
                nullptr);
            if (handle) {
                auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(handle, "vkGetInstanceProcAddr"));
                if (gipa) {
                    g_lib = handle;
                    g_gipa = gipa;
                    g_custom = true;
                    g_adrenotools = true;
                    g_path = full_path;
                    g_label = "custom (adrenotools): " + name;
                    if (env_true("POCKETNT_GPU_TURBO")) adrenotools_set_turbo(true);
                    return true;
                }
                dlclose(handle);
                set_error("adrenotools loaded libvulkan.so without vkGetInstanceProcAddr for " + name);
            } else {
                set_error("adrenotools_open_libvulkan failed for " + full_path + " (hooks: " + hook_dir + ")");
            }
        } else {
            std::fprintf(stderr, "[vkload] adrenotools hook libs missing in %s; trying direct dlopen\n", hook_dir.c_str());
        }
    }
#endif

    // Fallback: direct dlopen for bare Vulkan ICDs exporting vk_icdGetInstanceProcAddr.
    void* handle = dlopen(full_path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* e = dlerror();
        set_error("direct dlopen failed for " + full_path + ": " + (e ? e : "unknown"));
        return false;
    }
    using NegotiateFn = VkResult(VKAPI_PTR*)(uint32_t*);
    if (auto neg = reinterpret_cast<NegotiateFn>(dlsym(handle, "vk_icdNegotiateLoaderICDInterfaceVersion"))) {
        uint32_t ver = 5;
        (void)neg(&ver);
    }
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(handle, "vk_icdGetInstanceProcAddr"));
    if (!gipa) gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(handle, "vkGetInstanceProcAddr"));
    if (!gipa) {
        const char* e = dlerror();
        set_error(std::string("custom Vulkan library lacks vk_icdGetInstanceProcAddr/vkGetInstanceProcAddr: ") + (e ? e : ""));
        dlclose(handle);
        return false;
    }
    g_lib = handle;
    g_gipa = gipa;
    g_custom = true;
    g_adrenotools = false;
    g_path = full_path;
    g_label = "custom (direct): " + name;
    return true;
}

template <typename Fn>
bool resolve_proc(Fn& out, VkInstance inst, const char* name, bool required) {
    out = reinterpret_cast<Fn>(g_gipa ? g_gipa(inst, name) : nullptr);
    if (!out && required) {
        set_error(std::string("missing Vulkan entry point: ") + name);
        return false;
    }
    return true;
}

template <typename Fn>
bool resolve_dev_proc(Fn& out, VkDevice dev, const char* name) {
    out = reinterpret_cast<Fn>(p_vkGetDeviceProcAddr ? p_vkGetDeviceProcAddr(dev, name) : nullptr);
    if (!out && g_gipa && g_instance) {
        out = reinterpret_cast<Fn>(g_gipa(g_instance, name));
    }
    return out != nullptr;
}

}  // namespace

bool open_driver(const char* explicit_path) {
    if (g_lib && g_gipa) return true;
    g_error.clear();

    const char* wanted = explicit_path;
    if (!wanted || !*wanted) wanted = std::getenv("POCKETNT_VK_DRIVER");
    if (!wanted || !*wanted) wanted = std::getenv("POCKETNT_GPU_DRIVER");

    if (wanted && *wanted && std::strcmp(wanted, "system") != 0) {
        if (try_open_custom(wanted)) return true;
        if (env_true("POCKETNT_GPU_DRIVER_REQUIRED")) return false;
        std::fprintf(stderr, "[vkload] falling back to system libvulkan.so\n");
    }
    return try_open_system();
}

bool load_global() {
    if (!g_gipa) {
        if (!open_driver()) return false;
    }
    bool ok = true;
#define PNT_LOAD_G(name) ok &= resolve_proc(p_##name, VK_NULL_HANDLE, #name, true);
#define PNT_LOAD_GO(name) (void)resolve_proc(p_##name, VK_NULL_HANDLE, #name, false);
    PNT_VK_GLOBAL_FUNCS(PNT_LOAD_G)
    PNT_VK_GLOBAL_OPT_FUNCS(PNT_LOAD_GO)
#undef PNT_LOAD_G
#undef PNT_LOAD_GO
    return ok;
}

bool load_instance(VkInstance instance) {
    if (!g_gipa || !instance) return false;
    g_instance = instance;
    bool ok = true;
#define PNT_LOAD_I(name) ok &= resolve_proc(p_##name, instance, #name, true);
#define PNT_LOAD_IO(name) (void)resolve_proc(p_##name, instance, #name, false);
    PNT_VK_INSTANCE_FUNCS(PNT_LOAD_I)
    PNT_VK_INSTANCE_OPT_FUNCS(PNT_LOAD_IO)
#undef PNT_LOAD_I
#undef PNT_LOAD_IO
    return ok;
}

bool load_device(VkDevice device) {
    if (!device || !p_vkGetDeviceProcAddr) return false;
#define PNT_LOAD_D(name) (void)resolve_dev_proc(p_##name, device, #name);
    PNT_VK_DEVICE_FUNCS(PNT_LOAD_D)
#undef PNT_LOAD_D
    return p_vkGetDeviceQueue != nullptr;
}

PFN_vkVoidFunction get_instance_proc(VkInstance instance, const char* name) {
    return g_gipa ? g_gipa(instance, name) : nullptr;
}

bool using_custom() { return g_custom; }
bool used_adrenotools() { return g_adrenotools; }
const char* driver_label() { return g_label.c_str(); }
const char* driver_path() { return g_path.c_str(); }
const char* last_error() { return g_error.c_str(); }

void set_turbo(bool enabled) {
#ifdef POCKETNT_HAVE_ADRENOTOOLS
    adrenotools_set_turbo(enabled);
#else
    (void)enabled;
#endif
}

}  // namespace vkload
