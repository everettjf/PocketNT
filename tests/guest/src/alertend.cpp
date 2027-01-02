// Threads that are ended just as they begin to wait for an address: each end comes at once, as none of them misses it and sleeps on.
#define _WIN32_WINNT 0x0A00
#include <windows.h>

#include <cstdio>

static volatile LONG never, begun;

static DWORD WINAPI waits(void*) {
    LONG zero = 0;
    InterlockedExchange(&begun, 1);
    for (;;) WaitOnAddress(&never, &zero, sizeof zero, INFINITE);
}

static DWORD WINAPI wakes(void*) {
    for (;;) WakeByAddressAll(const_cast<LONG*>(&never));
}

int main() {
    HANDLE other = CreateThread(nullptr, 0, wakes, nullptr, 0, nullptr);
    int late = 0, left = 0;
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f);
    const ULONGLONG until = GetTickCount64() + 15000;
    for (int i = 0; i < 1500 && GetTickCount64() < until; ++i) {
        begun = 0;
        HANDLE t = CreateThread(nullptr, 0, waits, nullptr, 0, nullptr);
        while (!begun) YieldProcessor();
        for (volatile int k = 0; k < i * 7 % 2000; k = k + 1) {}
        QueryPerformanceCounter(&a);
        TerminateThread(t, 7);
        if (WaitForSingleObject(t, 5000) != WAIT_OBJECT_0) ++left;
        QueryPerformanceCounter(&b);
        if ((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart >= 90) ++late;
        CloseHandle(t);
    }
    TerminateThread(other, 0);
    printf("not ended: %d, late: %s\n", left, late > 3 ? "many" : "none");
}
