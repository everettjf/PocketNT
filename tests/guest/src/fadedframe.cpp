// A window with a title bar that is faded with SetLayeredWindowAttributes: it has the same frame at every opacity.
// The margins at which it is sized are not seen, and what is behind shows there. They came into view with the first step below 255,
// so that the window looked wider than before.
#include <windows.h>
#include <cstdio>
#include <cstdlib>

static void pump() {
    for (int i = 0; i < 25; ++i, Sleep(10))
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
}

static bool near_to(int a, int b) { return abs(a - b) <= 2; }

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    WNDCLASSW k{};
    k.lpfnWndProc = DefWindowProcW;
    k.lpszClassName = L"behind";
    k.hbrBackground = CreateSolidBrush(RGB(0, 200, 0));
    RegisterClassW(&k);
    k.lpszClassName = L"faded";
    k.hbrBackground = CreateSolidBrush(RGB(200, 0, 100));
    RegisterClassW(&k);
    CreateWindowExW(WS_EX_TOPMOST, L"behind", L"", WS_POPUP | WS_VISIBLE, 0, 0, 600, 400, nullptr, nullptr, nullptr, nullptr);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"faded", L"Faded", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 80, 400, 240, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(w);
    bool good = true;
    const int steps[] = {-1, 255, 254, 128, 40, 255};
    for (int alpha : steps) {
        if (alpha >= 0) {
            SetWindowLongW(w, GWL_EXSTYLE, GetWindowLongW(w, GWL_EXSTYLE) | WS_EX_LAYERED);
            SetLayeredWindowAttributes(w, 0, BYTE(alpha), LWA_ALPHA);
        }
        pump();
        RECT r, c;
        GetWindowRect(w, &r);
        GetClientRect(w, &c);
        MapWindowPoints(w, nullptr, reinterpret_cast<POINT*>(&c), 2);
        const int middle = (c.top + c.bottom) / 2, a = alpha < 0 ? 255 : alpha;
        const POINT margins[] = {{r.left + 2, middle}, {r.right - 3, middle}, {(c.left + c.right) / 2, r.bottom - 3}};
        HDC s = GetDC(nullptr);
        bool ok = c.left - r.left > 4;
        for (const POINT& p : margins) {
            const COLORREF px = GetPixel(s, p.x, p.y);
            ok = ok && !GetRValue(px) && !GetBValue(px) && GetGValue(px) > 100;  // green, in the shadow of the window
        }
        const COLORREF in = GetPixel(s, c.left + 30, middle), bar = GetPixel(s, c.left + 150, c.top - 4);
        ok = ok && near_to(GetRValue(in), 200 * a / 255) && near_to(GetGValue(in), 200 * (255 - a) / 255) && near_to(GetBValue(in), 100 * a / 255);
        ok = ok && abs(GetRValue(bar) - 255 * a / 255) < 24;  // the title bar is light, and fades as well
        printf("opacity %d: %s", alpha, ok ? "ok\n" : "");
        if (!ok) printf("margins %06lx %06lx %06lx, inside %06lx, title bar %06lx\n", GetPixel(s, margins[0].x, middle), GetPixel(s, margins[1].x, middle),
                        GetPixel(s, margins[2].x, margins[2].y), in, bar);
        ReleaseDC(nullptr, s);
        good = good && ok;
    }
    return good ? 0 : 1;
}
