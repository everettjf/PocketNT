// A service that a program installed, and that starts by itself, needs Windows' session manager: else each could wait for the other. It is
// the service manager that hears this, which is known by the name of its program. So this one reads as itself, and again as services.exe.
#include <windows.h>

#include <cstdio>
#include <string>

static const wchar_t kKey[] = L"SYSTEM\\CurrentControlSet\\Services\\PntOrder";

static void read(HKEY key, const char* what) {
    wchar_t all[64] = L"";
    DWORD size = sizeof all, later = 0, four = 4;
    const LSTATUS s = RegQueryValueExW(key, L"DependOnService", nullptr, nullptr, reinterpret_cast<BYTE*>(all), &size);
    printf("  %s: needs", what);
    if (s) printf(" nothing");
    for (const wchar_t* one = all; !s && *one; one += wcslen(one) + 1) printf(" %ls", one);
    if (!s) printf(", %lu bytes", size);
    printf(", later %d\n", !RegQueryValueExW(key, L"DelayedAutostart", nullptr, nullptr, reinterpret_cast<BYTE*>(&later), &four) && later);
}

// Edge's updater starts only when it is asked for: the service manager hears so, and the registry keeps what its installer wrote.
static void starts(const wchar_t* name, const wchar_t* image) {
    const std::wstring path = std::wstring(L"SYSTEM\\CurrentControlSet\\Services\\") + name;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr)) return;
    DWORD start = 2, four = 4;
    RegSetValueExW(key, L"Start", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&start), 4);
    RegSetValueExW(key, L"ImagePath", 0, REG_EXPAND_SZ, reinterpret_cast<const BYTE*>(image), static_cast<DWORD>((wcslen(image) + 1) * sizeof(wchar_t)));
    start = 99;
    RegQueryValueExW(key, L"Start", nullptr, nullptr, reinterpret_cast<BYTE*>(&start), &four);
    printf("  %ls: start %lu\n", name, start);
    RegCloseKey(key);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, path.c_str());
}

// Its scheduled tasks do not start it either. The Task Scheduler is in a svchost.exe, so this is one, too.
static void runs(const wchar_t* with) {
    std::wstring line = std::wstring(L"\"C:\\t\\MicrosoftEdgeUpdate.exe\" ") + with;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(L"C:\\t\\MicrosoftEdgeUpdate.exe", line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        printf("  %ls: error %lu\n", with, GetLastError());
        return;
    }
    DWORD code = 99;
    WaitForSingleObject(pi.hProcess, 30000);
    GetExitCodeProcess(pi.hProcess, &code);
    printf("  %ls: ran, %lu\n", with, code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

int wmain(int, wchar_t** args) {
    const std::wstring self = args[0];
    if (self.find(L"MicrosoftEdgeUpdate.exe") != std::wstring::npos) return 7;  // what runs() starts
    printf("%ls\n", self.substr(self.find_last_of(L'\\') + 1).c_str());
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, kKey, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr)) return 1;
    const DWORD automatic = 2, demand = 3;
    static const wchar_t two[] = L"RpcSs\0Power\0", own[] = L"RpcSs\0lsm\0";
    RegSetValueExW(key, L"Start", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&automatic), 4);
    read(key, "by itself");
    RegSetValueExW(key, L"DependOnService", 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(two), sizeof two);
    read(key, "with others");
    RegSetValueExW(key, L"DependOnService", 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(own), sizeof own);
    read(key, "says so itself");
    RegSetValueExW(key, L"Start", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&demand), 4);
    read(key, "on demand");
    RegCloseKey(key);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, kKey);
    starts(L"edgeupdatePntTest", L"\"C:\\Program Files (x86)\\Microsoft\\EdgeUpdate\\MicrosoftEdgeUpdate.exe\" /svc");
    starts(L"edgeupdatePntOther", L"C:\\t\\other.exe");
    starts(L"PntUpdate", L"C:\\t\\MicrosoftEdgeUpdate.exe");
    for (const wchar_t* with : {L"/c", L"/ua /installsource scheduler", L"/ua /installsource core", L"/svc"}) runs(with);
    return 0;
}
