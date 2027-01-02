// DwmFlush waits for the next picture of the desktop: programs take their pace from it.
#include <windows.h>
#include <dwmapi.h>
#include <cstdio>

int main() {
    HRESULT bad = S_OK;
    DwmFlush();
    const ULONGLONG from = GetTickCount64();
    for (int i = 0; i < 60; ++i)
        if (HRESULT r = DwmFlush(); FAILED(r)) bad = r;
    const ULONGLONG took = GetTickCount64() - from;
    // 60 pictures: a quarter of a second on a screen with 240 a second, two on a slow one.
    std::printf("DwmFlush: %08lx, waited %d\n", static_cast<unsigned long>(bad), took >= 200 && took < 5000);
}
