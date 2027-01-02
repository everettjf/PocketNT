// Threads that are ended just as they begin to wait for an address again: each end comes at once, as none of them misses it and sleeps on.
#define _WIN32_WINNT 0x0A00
#include <windows.h>

#include <cstdio>

static volatile LONG never, begun;

static DWORD WINAPI waits(void*) {
    LONG zero = 0;
    InterlockedExchange(&begun, 1);
    for (;;) WaitOnAddress(&never, &zero, sizeof zero, INFINITE);
}

int main() {
    int late = 0, left = 0;
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    const ULONGLONG until = GetTickCount64() + 8000;
    for (int i = 0; late < 20 && GetTickCount64() < until; ++i) {
        begun = 0;
        HANDLE t = CreateThread(nullptr, 0, waits, nullptr, 0, nullptr);
        while (!begun) YieldProcessor();
        if (i & 1) {  // it waits already, and is woken once more
            for (int k = 0; k < 20000; ++k) YieldProcessor();
            WakeByAddressAll(const_cast<LONG*>(&never));
        }
        QueryPerformanceCounter(&a);
        for (b = a; (b.QuadPart - a.QuadPart) * 10000000 / f.QuadPart < i % 300;) QueryPerformanceCounter(&b);  // up to 30 microseconds
        QueryPerformanceCounter(&a);
        TerminateThread(t, 7);
        if (WaitForSingleObject(t, 5000) != WAIT_OBJECT_0) ++left;
        QueryPerformanceCounter(&b);
        if ((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart >= 90) ++late;
        CloseHandle(t);
    }
    printf("not ended: %d, late: %s\n", left, late > 2 ? "many" : "none");
    if (late) fprintf(stderr, "%d late\n", late);
}
