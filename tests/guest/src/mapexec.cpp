// A file mapped as code can be written to and made executable again, as .NET does with an assembly:
// it maps the file, writes the relocations, and runs that code.
#include <windows.h>

#include <cstdio>

using Alloc2 = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
using Map3 = PVOID(WINAPI*)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);

static void show(const char* what, BOOL ok) {
    printf("%s: %d, error %lu\n", what, ok, ok ? 0 : GetLastError());
}

static HANDLE make_file(wchar_t* path) {
    GetTempPathW(MAX_PATH, path);
    lstrcatW(path, L"pnt-mapexec.bin");
    HANDLE f = CreateFileW(path, GENERIC_READ | GENERIC_WRITE | GENERIC_EXECUTE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return f;
    char page[4096]{};
    page[0] = 'A';
    DWORD n = 0;
    WriteFile(f, page, sizeof page, &n, nullptr);
    return f;
}

static void rewrite(void* view) {
    DWORD old = 0;
    BOOL copy = VirtualProtect(view, 4096, PAGE_WRITECOPY, &old);
    printf("write copy: %d, was %lx, error %lu\n", copy, old, copy ? 0 : GetLastError());
    if (copy) static_cast<char*>(view)[0] = 'B';
    BOOL exec = VirtualProtect(view, 4096, PAGE_EXECUTE_READ, &old);
    printf("execute again: %d, byte %c, error %lu\n", exec, static_cast<char*>(view)[0], exec ? 0 : GetLastError());
}

int main() {
    wchar_t path[MAX_PATH];
    HANDLE file = make_file(path);
    show("file", file != INVALID_HANDLE_VALUE);
    HANDLE map = CreateFileMappingW(file, nullptr, PAGE_EXECUTE_READ, 0, 0, nullptr);
    show("mapping", map != nullptr);
    void* view = MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_EXECUTE, 0, 0, 4096);
    show("view", view != nullptr);
    if (view) {
        rewrite(view);
        UnmapViewOfFile(view);
    }

    HMODULE mem = LoadLibraryW(L"api-ms-win-core-memory-l1-1-6.dll");
    auto alloc2 = mem ? reinterpret_cast<Alloc2>(GetProcAddress(mem, "VirtualAlloc2")) : nullptr;
    auto map3 = mem ? reinterpret_cast<Map3>(GetProcAddress(mem, "MapViewOfFile3")) : nullptr;
    show("placeholder functions", alloc2 && map3);
    void* reserved = alloc2 ? alloc2(GetCurrentProcess(), nullptr, 0x10000, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER,
                                     PAGE_NOACCESS, nullptr, 0)
                            : nullptr;
    show("placeholder", reserved != nullptr);
    BOOL split = reserved && VirtualFree(reserved, 4096, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER);
    show("split", split);
    void* part = split && map3 ? map3(map, GetCurrentProcess(), reserved, 0, 4096, MEM_REPLACE_PLACEHOLDER,
                                      PAGE_EXECUTE_READ, nullptr, 0)
                               : nullptr;
    show("replace", part != nullptr);
    if (part) {
        rewrite(part);
        UnmapViewOfFileEx(part, MEM_PRESERVE_PLACEHOLDER);
    }
    if (reserved) VirtualFree(reserved, 0, MEM_RELEASE);
    if (map) CloseHandle(map);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    DeleteFileW(path);
    return 0;
}
