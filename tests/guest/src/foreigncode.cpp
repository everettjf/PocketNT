// An x64 program starts a program for ARM64 and wants x64 code to run in it, as overlays of games do: what each way answers, and whether the
// other program lives on.
#define _WIN32_WINNT 0x0A00
#include <windows.h>

#include <cstdio>
#include <initializer_list>

static const char* g_line;
static PROCESS_INFORMATION start() {
    STARTUPINFOA si{sizeof si};
    PROCESS_INFORMATION p{};
    char line[300];
    lstrcpyA(line, g_line);
    if (!CreateProcessA(nullptr, line, nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &si, &p)) printf("not started %lu\n", GetLastError());
    return p;
}

static void end(const char* what, PROCESS_INFORMATION& p) {
    ResumeThread(p.hThread);
    DWORD code = 0;
    const DWORD w = WaitForSingleObject(p.hProcess, 15000);
    GetExitCodeProcess(p.hProcess, &code);
    printf("%s: %s %lx\n", what, w ? "stays" : "ended with", code);
    TerminateProcess(p.hProcess, 0);
}

static void* put(PROCESS_INFORMATION& p, const unsigned char* code, SIZE_T n) {
    void* at = VirtualAllocEx(p.hProcess, nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    const DWORD e = at ? 0 : GetLastError();
    SIZE_T done = 0;
    const BOOL w = WriteProcessMemory(p.hProcess, at, code, n, &done);
    printf("  memory %d (%lu), written %d\n", at != nullptr, e, w);
    return at;
}

static void machine(const char* line) {
    g_line = line;
    PROCESS_INFORMATION p = start();
    PROCESS_MACHINE_INFORMATION mi{};
    GetProcessInformation(p.hProcess, ProcessMachineTypeInfo, &mi, sizeof mi);
    printf("%s: %x\n", line, mi.ProcessMachine);
    TerminateProcess(p.hProcess, 0);
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    printf("this one is %d bits, %s\n", (int)sizeof(void*) * 8, sizeof(void*) == 4 ? "x86" :
#ifdef __aarch64__
           "ARM64"
#else
           "x64"
#endif
    );
    for (const char* l : {"C:\\Windows\\System32\\cmd.exe", "C:\\Windows\\System32\\rundll32.exe", "C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe", "C:\\Windows\\explorer.exe", "C:\\Windows\\Sysnative\\cmd.exe"}) machine(l);
#ifndef __x86_64__
    return 0;
#else
    g_line = argv[1];
    static const unsigned char ret[] = {0x31, 0xC0, 0xC3};  // xor eax, eax; ret
    PROCESS_INFORMATION p = start();
    USHORT machine = 1, native = 1;
    BOOL wow = 9;
    IsWow64Process(p.hProcess, &wow);
    IsWow64Process2(p.hProcess, &machine, &native);
    PROCESS_MACHINE_INFORMATION mi{};
    GetProcessInformation(p.hProcess, ProcessMachineTypeInfo, &mi, sizeof mi);
    printf("wow %d, machine %x, native %x, of the process %x\n", wow, machine, native, mi.ProcessMachine);
    end("nothing done", p);

    p = start();
    void* at = put(p, ret, sizeof ret);
    HANDLE t = CreateRemoteThread(p.hProcess, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(at), nullptr, 0, nullptr);
    printf("  thread %d (%lu)\n", t != nullptr, t ? 0 : GetLastError());
    if (t) {
        DWORD c = 9;
        const DWORD w = WaitForSingleObject(t, 5000);
        GetExitCodeThread(t, &c);
        printf("  it %s %lx\n", w ? "stays" : "ended with", c);
    }
    end("a thread", p);

    p = start();
    at = put(p, ret, sizeof ret);
    const DWORD q = QueueUserAPC(reinterpret_cast<PAPCFUNC>(at), p.hThread, 0);
    printf("  APC %lu (%lu)\n", q, q ? 0 : GetLastError());
    end("an APC", p);

    p = start();
    CONTEXT c{};
    c.ContextFlags = CONTEXT_FULL;
    BOOL g = GetThreadContext(p.hThread, &c);
    printf("  context %d (%lu), Rip %d, Rcx %d, flags %lx\n", g, g ? 0 : GetLastError(), c.Rip != 0, c.Rcx != 0, c.ContextFlags);
    // jmp [rip]; the address: on to where it was
    unsigned char jump[14] = {0xFF, 0x25, 0, 0, 0, 0};
    *reinterpret_cast<DWORD64*>(jump + 6) = c.Rip;
    at = put(p, jump, sizeof jump);
    c.Rip = reinterpret_cast<DWORD64>(at);
    g = SetThreadContext(p.hThread, &c);
    printf("  set %d (%lu)\n", g, g ? 0 : GetLastError());
    end("another place to begin", p);
#endif
}
