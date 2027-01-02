// A window that is maximized or restored is shown with its new size once the program has painted it: what it only erased is not seen.
#include <windows.h>
#include <stdio.h>

static const COLORREF kErased = RGB(220, 20, 30), kPainted = RGB(30, 90, 200);
static volatile LONG g_erased, g_painted, g_stop;
static POINT g_at;

static void fill(HWND h, HDC dc, COLORREF color) {
    HBRUSH b = CreateSolidBrush(color);
    RECT r;
    GetClientRect(h, &r);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_ERASEBKGND) return fill(h, (HDC)w, kErased), 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT p;
        HDC dc = BeginPaint(h, &p);
        Sleep(60);  // it has much to do
        fill(h, dc, kPainted);
        EndPaint(h, &p);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

// What is on the screen where the window is before and after.
static DWORD WINAPI look(void*) {
    HDC screen = GetDC(0);
    while (!g_stop) {
        const COLORREF c = GetPixel(screen, g_at.x, g_at.y);
        if (c == kErased) InterlockedIncrement(&g_erased);
        if (c == kPainted) InterlockedIncrement(&g_painted);
        Sleep(1);
    }
    ReleaseDC(0, screen);
    return 0;
}

static void pump(DWORD ms) {
    MSG m;
    for (const DWORD began = GetTickCount(); GetTickCount() - began < ms; Sleep(1))
        while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageA(&m);
}

static void show(const char* what, HWND h, int how) {
    g_erased = g_painted = g_stop = 0;
    HANDLE t = CreateThread(0, 0, look, 0, 0, 0);
    ShowWindow(h, how);
    pump(900);
    g_stop = 1;
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    printf("%s: painted %s, only erased %s\n", what, g_painted ? "seen" : "not seen", g_erased ? "seen" : "not seen");
}

int main() {
    WNDCLASSA c = {};
    c.style = CS_HREDRAW | CS_VREDRAW;
    c.lpfnWndProc = proc;
    c.hInstance = GetModuleHandleA(0);
    c.lpszClassName = "paintfirst";
    RegisterClassA(&c);
    HWND h = CreateWindowA("paintfirst", "painted first", WS_OVERLAPPEDWINDOW, 60, 60, 400, 300, 0, 0, 0, 0);
    ShowWindow(h, SW_SHOW);
    pump(600);
    g_at = {60 + 360, 60 + 250};  // near the lower right corner
    show("maximized", h, SW_MAXIMIZE);
    show("restored", h, SW_RESTORE);
    DestroyWindow(h);
    puts("done");
}
