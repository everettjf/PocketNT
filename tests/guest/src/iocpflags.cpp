// FileIoCompletionNotificationInformation: a handle's completion flags start at 0, a set adds to them, and a query tells them.
// Named pipes are asked the same way, as a program that talks over one does when it starts.
#include <windows.h>
#include <winternl.h>
#include <stdio.h>

extern "C" NTSTATUS NTAPI NtQueryInformationFile(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);

struct Info {
    ULONG Flags;
};

static const FILE_INFORMATION_CLASS kClass = static_cast<FILE_INFORMATION_CLASS>(41);

static void query(const char* tag, HANDLE h, ULONG len = sizeof(Info)) {
    IO_STATUS_BLOCK io{};
    Info info{};
    info.Flags = 0xFFFFFFFFu;
    const NTSTATUS s = NtQueryInformationFile(h, &io, &info, len, kClass);
    if (s) printf("%s: status 0x%08lx\n", tag, static_cast<unsigned long>(s));
    else printf("%s: flags 0x%lx, %llu bytes\n", tag, info.Flags, static_cast<unsigned long long>(io.Information));
}

static void set_modes(const char* tag, HANDLE h, ULONG flags) {
    const BOOL ok = SetFileCompletionNotificationModes(h, static_cast<UCHAR>(flags));
    printf("%s: set 0x%lx %s\n", tag, flags, ok ? "yes" : "no");
}

int main() {
    HANDLE file = CreateFileW(L"C:\\t\\iocpflags.txt", GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return printf("no file: %lu\n", GetLastError()), 1;
    query("file", file);
    query("file short", file, 3);
    CloseHandle(file);

    HANDLE ov = CreateFileW(L"C:\\t\\iocpflags-ov.txt", GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    if (ov == INVALID_HANDLE_VALUE) return printf("no overlapped file: %lu\n", GetLastError()), 1;
    query("overlapped", ov);
    set_modes("overlapped", ov, FILE_SKIP_COMPLETION_PORT_ON_SUCCESS);
    query("overlapped after skip-port", ov);
    set_modes("overlapped", ov, FILE_SKIP_SET_EVENT_ON_HANDLE);
    query("overlapped after skip-event", ov);
    CloseHandle(ov);

    wchar_t name[80];
    swprintf(name, 80, L"\\\\.\\pipe\\pnt-iocpflags-%lu", GetCurrentProcessId());
    HANDLE server = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, nullptr);
    if (server == INVALID_HANDLE_VALUE) return printf("no pipe: %lu\n", GetLastError()), 1;
    OVERLAPPED conn{};
    conn.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ConnectNamedPipe(server, &conn);
    HANDLE client = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (client == INVALID_HANDLE_VALUE) return printf("no client: %lu\n", GetLastError()), 1;
    WaitForSingleObject(conn.hEvent, 2000);
    query("pipe client", client);
    set_modes("pipe client", client, FILE_SKIP_COMPLETION_PORT_ON_SUCCESS);
    query("pipe client after skip-port", client);
    query("pipe server", server);
    CloseHandle(client);
    CloseHandle(server);
    CloseHandle(conn.hEvent);
    DeleteFileW(L"C:\\t\\iocpflags.txt");
    DeleteFileW(L"C:\\t\\iocpflags-ov.txt");
}
