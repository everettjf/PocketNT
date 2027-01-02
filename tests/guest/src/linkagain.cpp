// A symbolic link of the object manager that is there already, made again with OBJ_OPENIF: the one that is there is opened.
// Windows does so with those of an app container, for each program in it.
#include <windows.h>
#include <winternl.h>
#include <cstdio>

using Create = LONG(NTAPI*)(HANDLE*, ULONG, OBJECT_ATTRIBUTES*, UNICODE_STRING*);

int main() {
    auto create = reinterpret_cast<Create>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtCreateSymbolicLinkObject"));
    UNICODE_STRING name, to;
    RtlInitUnicodeString(&name, L"\\BaseNamedObjects\\pnt-linkagain");
    RtlInitUnicodeString(&to, L"\\BaseNamedObjects");
    OBJECT_ATTRIBUTES a;
    HANDLE first = nullptr, again = nullptr, other = nullptr;
    InitializeObjectAttributes(&a, &name, OBJ_CASE_INSENSITIVE, nullptr, nullptr);
    std::printf("made: %08lx\n", static_cast<unsigned long>(create(&first, 0xF0001, &a, &to)));
    std::printf("again: %08lx\n", static_cast<unsigned long>(create(&other, 0xF0001, &a, &to)));
    a.Attributes |= OBJ_OPENIF;
    LONG r = create(&again, 0xF0001, &a, &to);
    std::printf("again, or opened: %08lx, a handle %d\n", static_cast<unsigned long>(r), again != nullptr);
    RtlInitUnicodeString(&name, L"\\BaseNamedObjects");
    std::printf("where a directory is: %08lx\n", static_cast<unsigned long>(create(&other, 0xF0001, &a, &to)));
}
