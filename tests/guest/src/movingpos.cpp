// A window that is dragged at its title bar and says itself in WM_MOVING where it goes, by GetMessagePos, as some programs do. That has to
// be the place of the mouse message that the drag is at. It stayed where the drag began: the window moved once, and no further.
#include <windows.h>
#include <cstdio>

static POINT grab;  // from the window's corner
static int asked = 0, behind = 0;
static bool over = false;

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_MOVING) {
        const DWORD at = GetMessagePos();
        const int x = short(LOWORD(at)), y = short(HIWORD(at));
        RECT& r = *reinterpret_cast<RECT*>(lp);
        ++asked;
        if (x - grab.x != r.left || y - grab.y != r.top) ++behind;
        OffsetRect(&r, x - grab.x - r.left, y - grab.y - r.top);
        return TRUE;
    }
    if (m == WM_EXITSIZEMOVE) over = true;
    return DefWindowProcW(w, m, wp, lp);
}

static DWORD WINAPI user(void* p) {
    const POINT from = *static_cast<POINT*>(p);
    const auto button = [](DWORD what) {
        INPUT i{};
        i.type = INPUT_MOUSE;
        i.mi.dwFlags = what;
        SendInput(1, &i, sizeof i);
        Sleep(100);
    };
    SetCursorPos(from.x, from.y);
    Sleep(100);
    button(MOUSEEVENTF_LEFTDOWN);
    for (int i = 1; i <= 10; ++i) SetCursorPos(from.x + 15 * i, from.y + 9 * i), Sleep(40);
    button(MOUSEEVENTF_LEFTUP);
    return 0;
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    WNDCLASSW k{};
    k.lpfnWndProc = proc;
    k.lpszClassName = L"movingpos";
    RegisterClassW(&k);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"movingpos", L"Dragged", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 400, 200, nullptr, nullptr, nullptr, nullptr);
    SetForegroundWindow(w);
    RECT before, after;
    GetWindowRect(w, &before);
    POINT client{0, 0};
    ClientToScreen(w, &client);
    POINT from{client.x + 120, client.y - 8};
    grab = {from.x - before.left, from.y - before.top};
    HANDLE t = CreateThread(nullptr, 0, user, &from, 0, nullptr);
    for (const ULONGLONG end = GetTickCount64() + 8000; GetTickCount64() < end && !over; Sleep(5))
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
    WaitForSingleObject(t, 5000);
    GetWindowRect(w, &after);
    printf("asked while it moved: %s\n", asked > 1 ? "yes" : "no");
    printf("GetMessagePos behind the pointer: %s\n", behind ? "yes" : "no");
    printf("moved by %ld,%ld\n", after.left - before.left, after.top - before.top);
}
