// Windows dbgcore.dll!MiniDumpWriteDump walks 4 GB windows [start, start + 4 GB] with an off-by-one
// loop condition (addr <= end). When automatic allocations above 4 GB start at 0x100000000, start + 4 GB
// (e.g. 0x100020000) falls inside a MEM_COMMIT region and MiniDumpWriteDump loops forever.
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "child") == 0) {
#ifdef _WIN64
        using Alloc2 = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
        if (auto alloc2 = reinterpret_cast<Alloc2>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "VirtualAlloc2"))) {
            MEM_ADDRESS_REQUIREMENTS req{};
            req.LowestStartingAddress = reinterpret_cast<PVOID>(1ull << 32);
            MEM_EXTENDED_PARAMETER param{};
            param.Type = MemExtendedParameterAddressRequirements;
            param.Pointer = &req;
            void* p = alloc2(GetCurrentProcess(), nullptr, 2u << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, &param, 1);
            if (p) *static_cast<volatile char*>(p) = 1;
        }
#endif
        SetEvent(reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(std::strtoull(argv[2], nullptr, 10))));
        Sleep(20000);
        return 0;
    }

    using WriteDump = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, int, void*, void*, void*);
    HMODULE dbg = LoadLibraryW(L"dbghelp.dll");
    auto write = dbg ? reinterpret_cast<WriteDump>(GetProcAddress(dbg, "MiniDumpWriteDump")) : nullptr;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE event = CreateEventW(&sa, TRUE, FALSE, nullptr);
    wchar_t path[MAX_PATH], line[MAX_PATH + 48], file[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    swprintf(line, MAX_PATH + 48, L"\"%ls\" child %llu", path, static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(event)));
    PROCESS_INFORMATION pi{};
    STARTUPINFOW si{sizeof si};
    if (!write || !CreateProcessW(path, line, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        std::printf("minidump: failed to start child (%lu)\n", GetLastError());
        return 1;
    }
    WaitForSingleObject(event, 15000);
    GetTempPathW(MAX_PATH, file);
    wcscat(file, L"pnt-minidump4g.dmp");
    HANDLE f = CreateFileW(file, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    const ULONGLONG from = GetTickCount64();
    const BOOL ok = write(pi.hProcess, pi.dwProcessId, f, 0, nullptr, nullptr, nullptr);
    const ULONGLONG elapsed = GetTickCount64() - from;
    LARGE_INTEGER size{};
    GetFileSizeEx(f, &size);
    std::printf("minidump: ok %d, soon %d, nonempty %d\n", ok != 0, elapsed < 12000, size.QuadPart > 0);
    TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(f);
    CloseHandle(event);
    return 0;
}
