// The windows that the taskbar opens slide up and stay where they stop: Start, Quick Settings and the calendar. Waits for the desktop.
#include <windows.h>
#include <cstdio>

static bool desktop() {
    HWND view = FindWindowExW(FindWindowW(L"Progman", nullptr), nullptr, L"SHELLDLL_DefView", nullptr);
    return FindWindowExW(view, nullptr, L"SysListView32", nullptr) && FindWindowW(L"PntStart", nullptr);
}

static LONG top(HWND w) {
    RECT r{};
    GetWindowRect(w, &r);
    return r.top;
}

static void press(WORD key) {  // with the Windows key
    keybd_event(VK_LWIN, 0, 0, 0);
    keybd_event(key, 0, 0, 0);
    keybd_event(key, 0, KEYEVENTF_KEYUP, 0);
    keybd_event(VK_LWIN, 0, KEYEVENTF_KEYUP, 0);
}

static void open(const char *name, const wchar_t *of_class, WORD key) {
    HWND w = FindWindowW(of_class, nullptr);
    press(key);
    for (int i = 0; i < 500 && !IsWindowVisible(w); ++i) Sleep(10);
    LONG now = top(w), highest = now;
    for (const ULONGLONG until = GetTickCount64() + 1000; GetTickCount64() < until; Sleep(1)) {
        now = top(w);
        if (now < highest) highest = now;
    }
    printf("%s: open %d, stays where it stopped %d\n", name, IsWindowVisible(w), now == highest);
    press(key);
    for (int i = 0; i < 500 && IsWindowVisible(w); ++i) Sleep(10);
}

int main() {
    SetProcessDPIAware();
    for (int i = 0; i < 600 && !desktop(); ++i) Sleep(100);
    Sleep(3000);
    open("Start", L"PntStart", 'S');
    open("Quick Settings", L"PntQuickStatus", 'A');
    open("the calendar", L"PntNotifications", 'N');
}
