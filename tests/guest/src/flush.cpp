// DwmFlush returns with the next picture of the desktop, and programs take their pace from it: one that calls it in a loop must not run
// without a limit. With an argument: the numbers, too.
#include <windows.h>
#include <dwmapi.h>

#include <cstdio>

static double milliseconds() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return double(t.QuadPart) * 1000 / double(f.QuadPart);
}

// Limits and no rate, for phones change theirs: 20 pictures take 83 ms with 240 a second, the most there is, and 667 ms with 30.
static const int kCalls = 20;
static const double kLeast = 75, kMost = 2000;
static bool g_numbers;

struct Run {
    double work;  // milliseconds before each call
    HRESULT failed = S_OK;
    double took = 0;
};

static DWORD WINAPI flush(void* p) {
    Run& r = *static_cast<Run*>(p);
    DwmFlush();  // begin with a picture
    const double start = milliseconds();
    for (int i = 0; i < kCalls; ++i) {
        for (const double until = milliseconds() + r.work; milliseconds() < until;) {}
        if (HRESULT h = DwmFlush(); h != S_OK) r.failed = h;
    }
    r.took = milliseconds() - start;
    return 0;
}

static void show(const char* what, const Run& r) {
    std::printf("%s: %08lx, %s\n", what, static_cast<unsigned long>(r.failed), r.took < kLeast ? "too fast" : r.took > kMost ? "too slow" : "waits");
    if (g_numbers) std::printf("  %d calls in %.1f ms\n", kCalls, r.took);
}

int main(int argc, char**) {
    g_numbers = argc > 1;
    BOOL on = FALSE;
    const HRESULT h = DwmIsCompositionEnabled(&on);
    std::printf("composition: %08lx, %s\n", static_cast<unsigned long>(h), on ? "on" : "off");

    Run one{0}, busy{3}, a{0}, b{0};
    flush(&one);
    show("one thread", one);
    flush(&busy);
    show("with work in between", busy);
    HANDLE t = CreateThread(nullptr, 0, flush, &b, 0, nullptr);
    flush(&a);
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    show("two threads at once", a);
    show("  the other", b);
}
