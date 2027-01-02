// A screen that gets smaller moves windows to where they can be seen. Once it has its size again, they are where they were, but for one that
// was moved in between. (Windows then moves that one again, in proportion to the screen; here it stays.)
#include <windows.h>

#include <cstdio>

static void pump() {
    MSG m;
    for (int i = 0; i < 40; ++i, Sleep(10))
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}

static RECT place(HWND w) {
    RECT r;
    GetWindowRect(w, &r);
    return r;
}

static bool seen(HWND w) {
    const RECT r = place(w);
    return r.left >= 0 && r.left < 600 && r.top >= 0 && r.top < 440;
}

static HWND make(const wchar_t* title, int x, int y, DWORD style) {
    return CreateWindowExW(0, L"homeplace", title, style | WS_VISIBLE, x, y, 300, 200, nullptr, nullptr, nullptr, nullptr);
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    WNDCLASSW c{};
    c.lpfnWndProc = DefWindowProcW;
    c.lpszClassName = L"homeplace";
    RegisterClassW(&c);
    const int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    HWND stays = make(L"stays", w - 340, h - 300, WS_OVERLAPPEDWINDOW), moved = make(L"moved", w - 360, h - 320, WS_OVERLAPPEDWINDOW),
         fixed = make(L"fixed", w - 380, h - 340, WS_CAPTION | WS_SYSMENU), inside = make(L"inside", 20, 30, WS_OVERLAPPEDWINDOW);
    pump();
    const RECT a = place(stays), b = place(fixed), i = place(inside), o = place(moved);
    for (int round = 1; round <= 2; ++round) {
        DEVMODEW d{};
        d.dmSize = sizeof d;
        d.dmPelsWidth = 640, d.dmPelsHeight = 480;
        d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
        printf("smaller: %ld\n", ChangeDisplaySettingsW(&d, 0));
        pump();
        printf("seen: %d %d %d %d\n", seen(stays), seen(moved), seen(fixed), seen(inside));
        SetWindowPos(moved, nullptr, 50 * round, 60, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        ChangeDisplaySettingsW(nullptr, 0);
        pump();
        const RECT a2 = place(stays), b2 = place(fixed), i2 = place(inside), m = place(moved);
        printf("as before: %d %d %d, and the one that was moved: %d\n", EqualRect(&a, &a2), EqualRect(&b, &b2), EqualRect(&i, &i2), EqualRect(&o, &m));
    }
}
