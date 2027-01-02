// SearchboxTaskbarMode as Windows has it: 0 hides search, 1 is the icon only, 2 is the box with "Type here to search".
// A click beside Start opens Start when search is there; a click further along does so only for the box. Waits for the desktop.
#include <windows.h>
#include <stdio.h>

static const wchar_t kSearch[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Search";
static const wchar_t kAdvanced[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";

template <typename F> static bool wait(int seconds, F so) {
    for (int i = 0; i < seconds * 10 && !so(); ++i) Sleep(100);
    return so();
}

static HWND bar() { return FindWindowW(L"Shell_TrayWnd", nullptr); }
static HWND start() { return FindWindowW(L"PntStart", nullptr); }
static bool open() { return IsWindowVisible(start()) != 0; }

static bool desktop() {
    HWND view = FindWindowExW(FindWindowW(L"Progman", nullptr), nullptr, L"SHELLDLL_DefView", nullptr);
    return FindWindowExW(view, nullptr, L"SysListView32", nullptr) && bar();
}

static const char *yes(bool b) { return b ? "yes" : "no"; }

static int px(int v) {
    HDC dc = GetDC(nullptr);
    const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return MulDiv(v, dpi > 0 ? dpi : 96, 96);
}

static void dword(const wchar_t *key, const wchar_t *name, DWORD value) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr)) return;
    RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE *>(&value), sizeof value);
    RegCloseKey(k);
}

static void click_bar(int x) {
    HWND w = bar();
    RECT r{};
    GetWindowRect(w, &r);
    POINT p{x, (r.top + r.bottom) / 2};
    ScreenToClient(w, &p);
    PostMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p.x, p.y));
    PostMessageW(w, WM_LBUTTONUP, 0, MAKELPARAM(p.x, p.y));
}

static void close_start() {
    if (!open()) return;
    click_bar(px(20));
    wait(5, [] { return !open(); });
}

static void restart() {
    HWND w = bar();
    DWORD id = 0;
    if (w) GetWindowThreadProcessId(w, &id);
    if (id) {
        HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, id);
        if (p) {
            TerminateProcess(p, 0);
            WaitForSingleObject(p, 5000);
            CloseHandle(p);
        }
    }
    wait(10, [] { return !bar(); });
    ShellExecuteW(nullptr, nullptr, L"C:\\Windows\\System32\\pntshell.exe", nullptr, nullptr, SW_SHOWNORMAL);
    wait(60, desktop);
    Sleep(2000);
}

static bool opens_at(int x) {
    close_start();
    click_bar(x);
    const bool opened = wait(5, open);
    close_start();
    return opened;
}

static void look(const char *when, DWORD mode, DWORD small) {
    dword(kSearch, L"SearchboxTaskbarMode", mode);
    dword(kAdvanced, L"TaskbarSmallIcons", small);
    restart();
    const int button = px(small ? 36 : 46);
    const int beside = button + button / 2;
    const int further = button + px(small ? 80 : 104);
    printf("%s: beside Start %s, further %s\n", when, yes(opens_at(beside)), yes(opens_at(further)));
}

int main() {
    SetProcessDPIAware();
    if (!wait(90, desktop)) return printf("no desktop\n"), 1;
    Sleep(2000);
    look("hidden", 0, 0);
    look("icon", 1, 0);
    look("box", 2, 0);
    look("small icon", 1, 1);
    dword(kSearch, L"SearchboxTaskbarMode", 0);
    dword(kAdvanced, L"TaskbarSmallIcons", 0);
}
