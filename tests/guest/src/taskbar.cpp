// Another program puts its taskbar in the place of ours, as WinRust does: it hides ours, takes the work area, and gives both back when it closes.
// Ours has its room again then, and a window that was maximized all the time ends above it. Waits for the desktop.
#include <windows.h>
#include <stdio.h>

static RECT work() {
    RECT r{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &r, 0);
    return r;
}

static RECT place(HWND w) {
    RECT r{};
    GetWindowRect(w, &r);
    return r;
}

static const char *same(RECT a, RECT b) { return EqualRect(&a, &b) ? "yes" : "no"; }

static void pump(DWORD ms) {
    MSG m;
    for (const DWORD from = GetTickCount(); GetTickCount() - from < ms; Sleep(10))
        while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}

// The taskbar is there before it listens: in the desktop's first seconds its thread has other work.
static void until_it_answers(HWND bar) {
    DWORD_PTR r;
    for (int i = 0, soon = 0; i < 150 && soon < 5; ++i, pump(200)) soon = SendMessageTimeoutW(bar, WM_NULL, 0, 0, SMTO_NORMAL, 100, &r) ? soon + 1 : 0;
}

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HWND ours = 0;
    for (int i = 0; i < 300 && (!IsWindowVisible(ours) || work().bottom != place(ours).top); ++i, pump(100)) ours = FindWindowW(L"Shell_TrayWnd", 0);
    until_it_answers(ours);
    WNDCLASSW c{};
    c.lpfnWndProc = DefWindowProcW;
    c.lpszClassName = L"taskbar";
    RegisterClassW(&c);
    HWND large = CreateWindowW(L"taskbar", L"large", WS_OVERLAPPEDWINDOW, 50, 50, 400, 300, 0, 0, 0, 0);
    ShowWindow(large, SW_MAXIMIZE);
    const RECT room = work(), fits = place(large);
    const int cx = GetSystemMetrics(SM_CXSCREEN), cy = GetSystemMetrics(SM_CYSCREEN);
    // Hidden while a program has the whole screen, when it is not there anyway; and the screen changes before ours has looked around.
    HWND whole = CreateWindowExW(0, L"taskbar", L"whole", WS_POPUP | WS_VISIBLE, 0, 0, cx, cy, 0, 0, 0, 0);
    SetForegroundWindow(whole);
    pump(2500);
    printf("the whole screen is taken: ours hidden %s", IsWindowVisible(ours) ? "no" : "yes");
    ShowWindow(ours, SW_HIDE);
    DestroyWindow(whole);
    SetForegroundWindow(large);
    pump(5000);
    printf(", and after it was hidden by another one and the screen is free: %s\n", IsWindowVisible(ours) ? "no" : "yes");
    ShowWindow(ours, SW_SHOWNA);
    pump(2500);
    ShowWindow(ours, SW_HIDE);
    SendMessageW(ours, WM_DISPLAYCHANGE, 32, MAKELPARAM(cx, cy));
    printf("the screen changes: ours hidden %s", IsWindowVisible(ours) ? "no" : "yes");
    pump(5000);
    printf(", and later %s\n", IsWindowVisible(ours) ? "no" : "yes");
    ShowWindow(ours, SW_SHOWNA);
    pump(2500);
    for (int ours_first = 0; ours_first < 2; ++ours_first) {
        if (!ours_first) {  // some have their window much later
            ShowWindow(ours, SW_HIDE);
            pump(6000);
            printf("one without a window yet: ours hidden %s\n", IsWindowVisible(ours) ? "no" : "yes");
        }
        HWND its = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"taskbar", L"", WS_POPUP | WS_VISIBLE, 0, 0, cx, 40, 0, 0, 0, 0);
        ShowWindow(ours, SW_HIDE);
        RECT beside = {0, 40, cx, cy}, all = {0, 0, cx, cy};
        SystemParametersInfoW(SPI_SETWORKAREA, 0, &beside, 0);
        pump(2500);  // ours looks around once a second
        printf("another one is there: ours hidden %s, the work area left alone %s\n", IsWindowVisible(ours) ? "no" : "yes", same(work(), beside));
        if (ours_first) ShowWindow(ours, SW_SHOWNA), pump(1500);
        SystemParametersInfoW(SPI_SETWORKAREA, 0, &all, 0);
        SetWindowPos(large, 0, 0, 0, fits.right - fits.left, cy - 2 * fits.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(ours, SW_SHOWNA);
        DestroyWindow(its);
        pump(4000);
        printf("it gave back %s: ", ours_first ? "ours, then the screen" : "the screen, then ours");
        printf("ours there %s, its room %s, the maximized window above it %s\n",
               IsWindowVisible(ours) ? "yes" : "no", same(work(), room), same(place(large), fits));
    }
}
