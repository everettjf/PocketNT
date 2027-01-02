// A breakpoint that a debugger writes into a program, as Visual Studio does: where the thread is then, and that it goes on. And one that the
// program itself has, for its own handler.
#define _WIN32_WINNT 0x0A00
#include <windows.h>

#include <cstdio>
#include <cstring>

#if defined(__aarch64__)
#define PC_ Pc
static const unsigned char kBreak[] = {0x00, 0x00, 0x3E, 0xD4};  // brk #0xF000
#define BREAK_ __asm__ volatile("brk #0xF000")
#elif defined(__x86_64__)
#define PC_ Rip
static const unsigned char kBreak[] = {0xCC};
#define BREAK_ __asm__ volatile("int3")
#else
#define PC_ Eip
static const unsigned char kBreak[] = {0xCC};
#define BREAK_ __asm__ volatile("int3")
#endif

extern "C" __attribute__((noinline)) int marked(int a) {
    __asm__ volatile("" : "+r"(a));
    return a * 3;
}

static LONG CALLBACK handler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_BREAKPOINT) return EXCEPTION_CONTINUE_SEARCH;
    const long long off = static_cast<long long>(e->ContextRecord->PC_ - reinterpret_cast<ULONG_PTR>(e->ExceptionRecord->ExceptionAddress));
    printf("its own: the thread is %lld after the exception\n", off);
    if (!off) e->ContextRecord->PC_ += sizeof kBreak;
    return EXCEPTION_CONTINUE_EXECUTION;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) return marked(14);
    printf("built for a break of %d bytes\n", (int)sizeof kBreak);
    AddVectoredExceptionHandler(1, handler);
    BREAK_;
    printf("went on\n");

    char name[MAX_PATH], line[MAX_PATH + 16];
    GetModuleFileNameA(nullptr, name, sizeof name);
    snprintf(line, sizeof line, "\"%s\" child", name);
    STARTUPINFOA si{sizeof si};
    PROCESS_INFORMATION p{};
    if (!CreateProcessA(nullptr, line, nullptr, nullptr, FALSE, DEBUG_ONLY_THIS_PROCESS, nullptr, nullptr, &si, &p)) return 1;
    char* at = nullptr;
    unsigned char was[sizeof kBreak];
    SIZE_T n;
    DEBUG_EVENT e;
    while (WaitForDebugEvent(&e, 10000)) {
        DWORD answer = DBG_CONTINUE;
        if (e.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT) {
            at = static_cast<char*>(e.u.CreateProcessInfo.lpBaseOfImage) + (reinterpret_cast<char*>(&marked) - reinterpret_cast<char*>(GetModuleHandleW(nullptr)));
            ReadProcessMemory(p.hProcess, at, was, sizeof was, &n);
            printf("written: %d\n", WriteProcessMemory(p.hProcess, at, kBreak, sizeof kBreak, &n));
            FlushInstructionCache(p.hProcess, at, sizeof kBreak);
            if (e.u.CreateProcessInfo.hFile) CloseHandle(e.u.CreateProcessInfo.hFile);
        } else if (e.dwDebugEventCode == EXCEPTION_DEBUG_EVENT) {
            const auto& r = e.u.Exception.ExceptionRecord;
            HANDLE t = OpenThread(THREAD_ALL_ACCESS, FALSE, e.dwThreadId);
            CONTEXT c{};
            c.ContextFlags = CONTEXT_FULL;
            GetThreadContext(t, &c);
            const long long off = static_cast<long long>(c.PC_ - reinterpret_cast<ULONG_PTR>(r.ExceptionAddress));
            if (r.ExceptionAddress == at) {
                printf("there: %lx, the thread is %lld after it, %lu parameter\n", r.ExceptionCode, off, r.NumberParameters);
                WriteProcessMemory(p.hProcess, at, was, sizeof was, &n);
                FlushInstructionCache(p.hProcess, at, sizeof was);
                c.PC_ = reinterpret_cast<ULONG_PTR>(at);
                printf("set back: %d\n", SetThreadContext(t, &c));
            } else if (r.ExceptionCode == EXCEPTION_BREAKPOINT) {
                printf("the first, of Windows: the thread is %lld after it\n", off);
            } else {
                printf("another: %lx\n", r.ExceptionCode);
                answer = DBG_EXCEPTION_NOT_HANDLED;
            }
            CloseHandle(t);
        } else if (e.dwDebugEventCode == LOAD_DLL_DEBUG_EVENT) {
            if (e.u.LoadDll.hFile) CloseHandle(e.u.LoadDll.hFile);
        } else if (e.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT) {
            printf("ended with %lu\n", e.u.ExitProcess.dwExitCode);
            ContinueDebugEvent(e.dwProcessId, e.dwThreadId, DBG_CONTINUE);
            break;
        }
        ContinueDebugEvent(e.dwProcessId, e.dwThreadId, answer);
    }
}
