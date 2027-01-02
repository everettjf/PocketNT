// D3DKMTSetVidPnSourceOwner and D3DKMTQueryVidPnExclusiveOwnership track session-wide VidPn ownership.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static constexpr LONG kStatusInvalidHandle = static_cast<LONG>(0xC0000008);
static constexpr LONG kStatusProcessIsTerminating = static_cast<LONG>(0xC000010A);

struct KmtOpenAdapterGdi {
    WCHAR DeviceName[32];
    UINT32 hAdapter;
    LUID AdapterLuid;
    UINT32 VidPnSourceId;
};

struct KmtCloseAdapter {
    UINT32 hAdapter;
};

struct KmtCreateDevice {
    union {
        UINT32 hAdapter;
        VOID* pAdapter;
    };
    UINT32 Flags;
    UINT32 hDevice;
    VOID* pCommandBuffer;
    UINT32 CommandBufferSize;
    VOID* pAllocationList;
    UINT32 AllocationListSize;
    VOID* pPatchLocationList;
    UINT32 PatchLocationListSize;
};

struct KmtDestroyDevice {
    UINT32 hDevice;
};

struct KmtSetVidPnSourceOwner {
    UINT32 hDevice;
    const UINT32* pType;
    const UINT32* pVidPnSourceId;
    UINT32 VidPnSourceCount;
};

struct KmtQueryVidPnExclusiveOwnership {
    HANDLE hProcess;
    HWND hWindow;
    UINT32 VidPnSourceId;
    LUID AdapterLuid;
    UINT32 OwnerType;
};

struct KmtApi {
    LONG(WINAPI* open_gdi)(KmtOpenAdapterGdi*) = nullptr;
    LONG(WINAPI* close_adapter)(const KmtCloseAdapter*) = nullptr;
    LONG(WINAPI* create_dev)(KmtCreateDevice*) = nullptr;
    LONG(WINAPI* destroy_dev)(const KmtDestroyDevice*) = nullptr;
    LONG(WINAPI* set_owner)(const KmtSetVidPnSourceOwner*) = nullptr;
    LONG(WINAPI* query_owner)(KmtQueryVidPnExclusiveOwnership*) = nullptr;
};

static bool load_kmt(KmtApi& api) {
    HMODULE gdi = GetModuleHandleA("gdi32.dll");
    if (!gdi) return false;
    api.open_gdi = reinterpret_cast<decltype(api.open_gdi)>(
        reinterpret_cast<void*>(GetProcAddress(gdi, "D3DKMTOpenAdapterFromGdiDisplayName")));
    api.close_adapter = reinterpret_cast<decltype(api.close_adapter)>(
        reinterpret_cast<void*>(GetProcAddress(gdi, "D3DKMTCloseAdapter")));
    api.create_dev = reinterpret_cast<decltype(api.create_dev)>(
        reinterpret_cast<void*>(GetProcAddress(gdi, "D3DKMTCreateDevice")));
    api.destroy_dev = reinterpret_cast<decltype(api.destroy_dev)>(
        reinterpret_cast<void*>(GetProcAddress(gdi, "D3DKMTDestroyDevice")));
    api.set_owner = reinterpret_cast<decltype(api.set_owner)>(
        reinterpret_cast<void*>(GetProcAddress(gdi, "D3DKMTSetVidPnSourceOwner")));
    api.query_owner = reinterpret_cast<decltype(api.query_owner)>(
        reinterpret_cast<void*>(GetProcAddress(gdi, "D3DKMTQueryVidPnExclusiveOwnership")));
    return api.open_gdi && api.create_dev && api.destroy_dev && api.set_owner && api.query_owner;
}

static bool query_check(const KmtApi& api, HANDLE hp, HWND hw, LONG exp_st, UINT32 exp_owner,
                        UINT32 exp_src, LUID exp_luid, bool preserve_sentinel = false) {
    KmtQueryVidPnExclusiveOwnership qr{};
    qr.hProcess = hp;
    qr.hWindow = hw;
    qr.VidPnSourceId = 0xAAu;
    qr.AdapterLuid = {0x1234u, 0x5678};
    qr.OwnerType = 0xBBu;
    const LONG st = api.query_owner(&qr);
    if (st != exp_st) return false;
    if (preserve_sentinel) {
        return qr.VidPnSourceId == 0xAAu && qr.OwnerType == 0xBBu &&
               qr.AdapterLuid.LowPart == 0x1234u && qr.AdapterLuid.HighPart == 0x5678;
    }
    return qr.OwnerType == exp_owner && qr.VidPnSourceId == exp_src &&
           qr.AdapterLuid.LowPart == exp_luid.LowPart && qr.AdapterLuid.HighPart == exp_luid.HighPart;
}

static bool run_sub(const char* args, HANDLE* out_proc = nullptr) {
    char exe[MAX_PATH], cmd[MAX_PATH + 128];
    const DWORD n = GetModuleFileNameA(nullptr, exe, sizeof exe);
    if (!n || n >= sizeof exe) return false;
    std::snprintf(cmd, sizeof cmd, "\"%s\" %s", exe, args);
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    const DWORD w = WaitForSingleObject(pi.hProcess, 10000);
    DWORD code = 1;
    const BOOL got = GetExitCodeProcess(pi.hProcess, &code);
    if (out_proc) *out_proc = pi.hProcess;
    else CloseHandle(pi.hProcess);
    return w == WAIT_OBJECT_0 && got && code == 0;
}

int main(int argc, char** argv) {
    KmtApi api;
    if (!load_kmt(api)) return 1;

    if (argc >= 7 && std::strcmp(argv[1], "child") == 0) {
        const DWORD parent_pid = static_cast<DWORD>(std::strtoul(argv[2], nullptr, 10));
        HWND own = reinterpret_cast<HWND>(static_cast<uintptr_t>(std::strtoull(argv[3], nullptr, 16)));
        const UINT32 exp_src = static_cast<UINT32>(std::strtoul(argv[4], nullptr, 10));
        LUID exp_luid{};
        exp_luid.LowPart = static_cast<DWORD>(std::strtoul(argv[5], nullptr, 10));
        exp_luid.HighPart = static_cast<LONG>(std::strtol(argv[6], nullptr, 10));

        if (!query_check(api, GetCurrentProcess(), own, 0, 0, ~0u, {0, 0})) return 21;
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent_pid);
        if (!hp) return 22;
        const bool ok = query_check(api, hp, own, 0, 4u, exp_src, exp_luid);
        CloseHandle(hp);
        return ok ? 0 : 23;
    }

    if (argc >= 2 && std::strcmp(argv[1], "hold") == 0) {
        KmtOpenAdapterGdi oa{};
        lstrcpyW(oa.DeviceName, L"\\\\.\\DISPLAY1");
        if (api.open_gdi(&oa) != 0) return 31;
        KmtCreateDevice cd{};
        cd.hAdapter = oa.hAdapter;
        if (api.create_dev(&cd) != 0) return 32;
        UINT32 tp = 4u, src = oa.VidPnSourceId;
        KmtSetVidPnSourceOwner so{cd.hDevice, &tp, &src, 1};
        if (api.set_owner(&so) != 0) return 33;
        return 0;  // exit without releasing or destroying device
    }

    HMODULE w32u = LoadLibraryA("win32u.dll");
    void* sym = w32u ? reinterpret_cast<void*>(GetProcAddress(w32u, "NtGdiDdDDIQueryVidPnExclusiveOwnership")) : nullptr;
    if (w32u) FreeLibrary(w32u);
    if (!sym) return 2;

    KmtOpenAdapterGdi oa{};
    lstrcpyW(oa.DeviceName, L"\\\\.\\DISPLAY1");
    if (api.open_gdi(&oa) != 0) return 3;

    KmtCreateDevice cd{};
    cd.hAdapter = oa.hAdapter;
    if (api.create_dev(&cd) != 0) {
        if (api.close_adapter) {
            KmtCloseAdapter ca{oa.hAdapter};
            api.close_adapter(&ca);
        }
        return 4;
    }

    HWND own = CreateWindowExA(0, "STATIC", "fso9", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    int rc = 0;
    if (!own) rc = 5;

    if (!rc && !query_check(api, GetCurrentProcess(), own, 0, 0, ~0u, {0, 0})) rc = 6;
    if (!rc && !query_check(api, nullptr, own, kStatusInvalidHandle, 0, 0, {}, true)) rc = 7;
    if (!rc && !query_check(api, reinterpret_cast<HANDLE>(static_cast<uintptr_t>(0x1234)), own, kStatusInvalidHandle, 0, 0, {}, true)) rc = 8;

    const UINT32 types[] = {4u, 2u};
    for (UINT32 tp : types) {
        if (rc) break;
        UINT32 src = oa.VidPnSourceId;
        KmtSetVidPnSourceOwner so{cd.hDevice, &tp, &src, 1};
        if (api.set_owner(&so) != 0) { rc = 9; break; }
        if (!query_check(api, GetCurrentProcess(), own, 0, tp, src, oa.AdapterLuid)) { rc = 10; break; }
        if (!query_check(api, GetCurrentProcess(), GetDesktopWindow(), 0, tp, src, oa.AdapterLuid)) { rc = 11; break; }
        if (!query_check(api, GetCurrentProcess(), nullptr, 0, 0, 0, {}, true)) { rc = 12; break; }
        if (!query_check(api, GetCurrentProcess(), reinterpret_cast<HWND>(static_cast<uintptr_t>(0x123456)), 0, 0, 0, {}, true)) { rc = 13; break; }
        if (tp == 4u) {
            char args[128];
            std::snprintf(args, sizeof args, "child %lu %llx %u %lu %ld",
                          GetCurrentProcessId(), static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(own)),
                          oa.VidPnSourceId, static_cast<unsigned long>(oa.AdapterLuid.LowPart), oa.AdapterLuid.HighPart);
            if (!run_sub(args)) { rc = 14; break; }
        }
        KmtSetVidPnSourceOwner rel{cd.hDevice, nullptr, nullptr, 0};
        if (api.set_owner(&rel) != 0) { rc = 15; break; }
        if (!query_check(api, GetCurrentProcess(), own, 0, 0, ~0u, {0, 0})) { rc = 16; break; }
    }

    if (!rc) {
        HANDLE hp = nullptr;
        if (!run_sub("hold", &hp)) {
            if (hp) CloseHandle(hp);
            rc = 17;
        } else {
            if (!query_check(api, GetCurrentProcess(), own, 0, 0, ~0u, {0, 0}) ||
                !query_check(api, hp, own, kStatusProcessIsTerminating, 0, 0, {}, true))
                rc = 18;
            CloseHandle(hp);
        }
    }

    if (!rc) {
        UINT32 tp = 4u, src = oa.VidPnSourceId;
        KmtSetVidPnSourceOwner so{cd.hDevice, &tp, &src, 1};
        if (api.set_owner(&so) != 0) rc = 19;
    }

    KmtDestroyDevice dd{cd.hDevice};
    if (api.destroy_dev(&dd) != 0 && !rc) rc = 20;
    if (!rc && !query_check(api, GetCurrentProcess(), own, 0, 0, ~0u, {0, 0})) rc = 24;

    if (own) DestroyWindow(own);
    if (api.close_adapter) {
        KmtCloseAdapter ca{oa.hAdapter};
        api.close_adapter(&ca);
    }
    if (rc) return rc;

    std::puts("vidpn exclusive ownership: set, cross-process query, release, and exit cleanup ok");
    return 0;
}
