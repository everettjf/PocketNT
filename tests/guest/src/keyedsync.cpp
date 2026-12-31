// The default keyed event (NULL handle) and a critical section with several contenders.
#include <windows.h>
#include <cstdio>

using Keyed = LONG (NTAPI *)(HANDLE, PVOID, BOOLEAN, PLARGE_INTEGER);
static LONG g_key;

// A stuck worker may still own the lock or be using its caller's arguments.
static void require(bool ok, const char* step) {
    if (!ok) {
        std::printf("%s failed or timed out\n", step);
        TerminateProcess(GetCurrentProcess(), 1);
    }
}

static HANDLE start(LPTHREAD_START_ROUTINE routine, void* arg = nullptr) {
    HANDLE thread = CreateThread(nullptr, 0, routine, arg, 0, nullptr);
    require(thread != nullptr, "CreateThread");
    return thread;
}

static DWORD join(HANDLE thread, DWORD ms, const char* step) {
    DWORD code = 0;
    require(WaitForSingleObject(thread, ms) == WAIT_OBJECT_0 && GetExitCodeThread(thread, &code), step);
    CloseHandle(thread);
    return code;
}

static DWORD keyed(Keyed fn, DWORD ms) {
    LARGE_INTEGER timeout;
    timeout.QuadPart = -10000LL * ms;
    return static_cast<DWORD>(fn(nullptr, &g_key, FALSE, &timeout));
}

static DWORD WINAPI partner(void* arg) {
    return keyed(*static_cast<Keyed*>(arg), 3000);
}

static bool pair(const char* first, Keyed firstCall, Keyed secondCall) {
    HANDLE thread = start(partner, &firstCall);
    // A zero-timeout probe can only succeed when its partner is already queued.
    const ULONGLONG deadline = GetTickCount64() + 3000;
    DWORD second;
    do {
        second = keyed(secondCall, 0);
    } while (second == STATUS_TIMEOUT && WaitForSingleObject(thread, 1) == WAIT_TIMEOUT && GetTickCount64() < deadline);
    const DWORD result = join(thread, 5000, first);
    std::printf("%s first: %08lx then %08lx\n", first, result, second);
    return result == 0 && second == 0;
}

static constexpr int kThreads = 4, kRounds = 1000;
static CRITICAL_SECTION g_lock;
static HANDLE g_ready;
static LONG g_blocked, g_inside, g_overlap;
static int g_count;

static DWORD WINAPI contend(void*) {
    require(!TryEnterCriticalSection(&g_lock), "critical section already held");
    if (InterlockedIncrement(&g_blocked) == kThreads) SetEvent(g_ready);
    for (int i = 0; i < kRounds; ++i) {
        EnterCriticalSection(&g_lock);
        if (InterlockedIncrement(&g_inside) != 1) InterlockedIncrement(&g_overlap);
        if (i % 32 == 0) Sleep(0);
        ++g_count;
        InterlockedDecrement(&g_inside);
        LeaveCriticalSection(&g_lock);
    }
    return 0;
}

static bool critical() {
    HANDLE threads[kThreads];
    g_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    require(g_ready != nullptr, "CreateEvent");
    InitializeCriticalSection(&g_lock);
    EnterCriticalSection(&g_lock);
    for (HANDLE& t : threads) t = start(contend);
    require(WaitForSingleObject(g_ready, 5000) == WAIT_OBJECT_0, "contenders ready");
    LeaveCriticalSection(&g_lock);
    require(WaitForMultipleObjects(kThreads, threads, TRUE, 10000) == WAIT_OBJECT_0, "contenders done");
    for (HANDLE t : threads) CloseHandle(t);
    DeleteCriticalSection(&g_lock);
    CloseHandle(g_ready);
    std::printf("critical section: %ld blocked, %d increments, %ld overlaps\n", g_blocked, g_count, g_overlap);
    return g_blocked == kThreads && g_count == kThreads * kRounds && g_overlap == 0;
}

static DWORD WINAPI run(void*) {
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    auto wait = reinterpret_cast<Keyed>(GetProcAddress(nt, "NtWaitForKeyedEvent"));
    auto release = reinterpret_cast<Keyed>(GetProcAddress(nt, "NtReleaseKeyedEvent"));
    require(wait && release, "keyed event exports");
    const DWORD waited = keyed(wait, 20), released = keyed(release, 20);
    std::printf("unpaired: wait %08lx, release %08lx\n", waited, released);
    bool ok = waited == STATUS_TIMEOUT && released == STATUS_TIMEOUT;
    ok &= pair("wait", wait, release);
    ok &= pair("release", release, wait);
    ok &= critical();
    return ok ? 0 : 1;
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    // EnterCriticalSection has no timeout. Bound the whole test from another thread.
    return static_cast<int>(join(start(run), 25000, "keyedsync"));
}
