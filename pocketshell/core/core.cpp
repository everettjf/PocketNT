#include "core.h"
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>
#include <algorithm>
#include <cwctype>

struct Task { HWND h; HICON icon; RECT r; };
struct Tray { HWND h; UINT id, cb, ver; HICON icon; std::wstring tip; bool hidden; RECT r; };
static std::vector<Task> tasks;
static std::vector<Tray> trays;
static std::vector<App> apps, pinned;
static std::vector<Item> items;
static std::wstring query;
static HWND bar, menu;
static UINT shellMsg;
static int hot = -1;
static RECT startR;

static std::wstring SelfDir() {
    wchar_t p[MAX_PATH]; GetModuleFileNameW(0, p, MAX_PATH);
    std::wstring s = p; return s.substr(0, s.find_last_of(L'\\') + 1);
}
static bool Run(const std::wstring& f, const std::wstring& a = L"") {
    return (INT_PTR)ShellExecuteW(0, 0, f.c_str(), a.empty() ? 0 : a.c_str(), 0, SW_SHOWNORMAL) > 32;
}
static void Fallback() {
    if (!Run(SelfDir() + L"explorer_orig.exe")) Run(L"taskmgr.exe");
}
static LONG WINAPI Crash(EXCEPTION_POINTERS*) {
    SystemParametersInfoW(SPI_SETWORKAREA, 0, 0, 0);
    Fallback(); ExitProcess(1); return 0;
}
// 3 lần khởi động trong 60 giây = crash loop
static bool CrashLoop() {
    wchar_t p[MAX_PATH]; GetTempPathW(MAX_PATH, p); std::wstring f = std::wstring(p) + L"pocketshell.ini";
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    ULONGLONG now = (((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 10000000;
    ULONGLONG first = GetPrivateProfileIntW(L"s", L"t", 0, f.c_str());
    int n = GetPrivateProfileIntW(L"s", L"n", 0, f.c_str());
    ULONGLONG t = now % 1000000000;
    if (t < first || t - first > 60) { first = t; n = 0; }
    n++;
    WritePrivateProfileStringW(L"s", L"t", std::to_wstring(first).c_str(), f.c_str());
    WritePrivateProfileStringW(L"s", L"n", std::to_wstring(n).c_str(), f.c_str());
    return n >= 3;
}

static void Scan(const std::wstring& dir, std::vector<App>& out, int depth = 0) {
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName, path = dir + L"\\" + n;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 4) Scan(path, out, depth + 1); continue; }
        size_t dot = n.find_last_of(L'.'); if (dot == std::wstring::npos) continue;
        const wchar_t* e = n.c_str() + dot;
        if ((lstrcmpiW(e, L".lnk") && lstrcmpiW(e, L".exe")) || out.size() >= 200) continue;
        SHFILEINFOW si = {}; SHGetFileInfoW(path.c_str(), 0, &si, sizeof si, SHGFI_ICON | SHGFI_LARGEICON);
        out.push_back({n.substr(0, dot), path, si.hIcon});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
static void Free(std::vector<App>& v) { for (auto& a : v) if (a.icon) DestroyIcon(a.icon); v.clear(); }
static void LoadApps() {
    Free(apps); Free(pinned);
    wchar_t p[MAX_PATH];
    for (int id : {CSIDL_COMMON_PROGRAMS, CSIDL_PROGRAMS})
        if (SHGetFolderPathW(0, id, 0, 0, p) == S_OK) Scan(p, apps);
    std::sort(apps.begin(), apps.end(), [](const App& a, const App& b) { return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0; });
    if (SHGetFolderPathW(0, CSIDL_APPDATA, 0, 0, p) == S_OK) Scan(std::wstring(p) + L"\\PocketShell\\Pinned", pinned);
}

static HICON WinIcon(HWND h) {
    DWORD_PTR r = 0;
    SendMessageTimeoutW(h, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 50, &r);
    if (!r) r = GetClassLongPtrW(h, GCLP_HICON);
    return r ? (HICON)r : LoadIconW(0, (LPCWSTR)IDI_APPLICATION);
}
static BOOL CALLBACK EnumProc(HWND h, LPARAM) {
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (h == bar || h == menu || !IsWindowVisible(h) || !GetWindowTextLengthW(h)) return TRUE;
    if ((ex & WS_EX_TOOLWINDOW) || (GetWindow(h, GW_OWNER) && !(ex & WS_EX_APPWINDOW))) return TRUE;
    for (auto& t : tasks) if (t.h == h) return TRUE;
    tasks.push_back({h, WinIcon(h), {}});
    return TRUE;
}
static void Refresh() {
    tasks.erase(std::remove_if(tasks.begin(), tasks.end(), [](const Task& t) { return !IsWindow(t.h) || !IsWindowVisible(t.h); }), tasks.end());
    EnumWindows(EnumProc, 0);
    trays.erase(std::remove_if(trays.begin(), trays.end(), [](const Tray& t) {
        if (IsWindow(t.h)) return false; if (t.icon) DestroyIcon(t.icon); return true; }), trays.end());
    InvalidateRect(bar, 0, FALSE);
}

// Giao thức Shell_NotifyIcon: dữ liệu luôn theo bố cục 32-bit
struct Nid { DWORD cb, hwnd; UINT id, flags, msg; DWORD icon; WCHAR tip[128]; DWORD state, mask; WCHAR info[256]; UINT ver; };
static BOOL OnTray(COPYDATASTRUCT* cd) {
    if (cd->dwData != 1 || cd->cbData < 8 + 24) return FALSE;
    DWORD op = ((DWORD*)cd->lpData)[1];
    Nid n = {}; memcpy(&n, (BYTE*)cd->lpData + 8, std::min<size_t>(cd->cbData - 8, sizeof n));
    HWND h = (HWND)(LONG_PTR)(LONG)n.hwnd;
    auto it = std::find_if(trays.begin(), trays.end(), [&](const Tray& t) { return t.h == h && t.id == n.id; });
    if (op == NIM_DELETE) {
        if (it == trays.end()) return FALSE;
        if (it->icon) DestroyIcon(it->icon); trays.erase(it);
    } else if (op == NIM_SETVERSION) {
        if (it == trays.end()) return FALSE; it->ver = n.ver;
    } else {
        if (it == trays.end()) {
            if (op != NIM_ADD) return FALSE;
            trays.push_back({h, n.id, 0, 0, 0, L"", false, {}}); it = trays.end() - 1;
        }
        if (n.flags & NIF_MESSAGE) it->cb = n.msg;
        if (n.flags & NIF_ICON) { if (it->icon) DestroyIcon(it->icon); it->icon = CopyIcon((HICON)(LONG_PTR)(LONG)n.icon); }
        if (n.flags & NIF_TIP) it->tip.assign(n.tip, wcsnlen(n.tip, 128));
        if (n.flags & NIF_STATE && n.mask & NIS_HIDDEN) it->hidden = n.state & NIS_HIDDEN;
    }
    InvalidateRect(bar, 0, FALSE);
    return TRUE;
}
static void TrayClick(const Tray& t, UINT m, POINT p) {
    DWORD pid; GetWindowThreadProcessId(t.h, &pid); AllowSetForegroundWindow(pid);
    auto send = [&](UINT x) {
        if (t.ver >= 4) PostMessageW(t.h, t.cb, MAKEWPARAM(p.x, p.y), MAKELPARAM(x, t.id));
        else PostMessageW(t.h, t.cb, t.id, x);
    };
    send(m);
    if (t.ver >= 3 && m == WM_RBUTTONUP) send(WM_CONTEXTMENU);
    if (t.ver >= 3 && m == WM_LBUTTONUP) send(NIN_SELECT);
}

static void Relayout() {
    items.clear(); skin.layout(items, apps, pinned, query); hot = -1; InvalidateRect(menu, 0, FALSE);
}
static void ToggleMenu() {
    if (IsWindowVisible(menu)) { ShowWindow(menu, SW_HIDE); return; }
    query.clear(); LoadApps(); Relayout();
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    int w = std::min(skin.menuW, sw), h = std::min(skin.menuH, sh - skin.barH);
    SetWindowPos(menu, HWND_TOPMOST, skin.centered ? (sw - w) / 2 : 0, sh - skin.barH - h - (skin.centered ? 8 : 0), w, h, SWP_SHOWWINDOW);
    skin.shape(menu); SetForegroundWindow(menu); SetFocus(menu);
}
static void Launch(const Item& i) {
    ShowWindow(menu, SW_HIDE);
    Run(i.cmd, i.args);
}

static void Icon(HDC dc, HICON i, RECT r, int s) {
    DrawIconEx(dc, (r.left + r.right - s) / 2, (r.top + r.bottom - s) / 2, i, s, s, 0, 0, DI_NORMAL);
}
static void Text(HDC dc, const std::wstring& s, RECT r, UINT f) {
    DrawTextW(dc, s.c_str(), -1, &r, f | DT_NOPREFIX | DT_END_ELLIPSIS);
}
static void PaintBar(HDC dc, RECT c) {
    Fill(dc, c, skin.bar);
    RECT line = {0, 0, c.right, 1}; Fill(dc, line, RGB(70, 70, 70));
    SYSTEMTIME t; GetLocalTime(&t); wchar_t clk[32];
    wsprintfW(clk, L"%02d:%02d\n%02d/%02d/%d", t.wHour, t.wMinute, t.wDay, t.wMonth, t.wYear);
    RECT cr = {c.right - 90, 4, c.right - 4, c.bottom}; Text(dc, clk, cr, DT_CENTER);
    int x = c.right - 94;
    for (auto& tr : trays) {
        SetRectEmpty(&tr.r);
        if (tr.hidden || !tr.icon) continue;
        x -= 24; tr.r = {x, 0, x + 24, c.bottom}; Icon(dc, tr.icon, tr.r, 16);
    }
    int w = skin.btnW, n = (int)tasks.size(), room = x - w;
    if (n && n * w > room) w = std::max(20, room / n);
    int left = 0;
    if (skin.centered) left = std::max(0, std::min((int)(c.right - (n * w + skin.btnW)) / 2, x - n * w - skin.btnW));
    startR = {left, 0, left + skin.btnW, c.bottom}; skin.drawStart(dc, startR);
    x = startR.right;
    HWND fg = GetForegroundWindow();
    for (auto& k : tasks) {
        k.r = {x, 1, x + w, c.bottom}; x += w;
        if (k.h == fg) Fill(dc, k.r, skin.hot);
        Icon(dc, k.icon, k.r, std::min(24, w - 4));
        skin.drawRunning(dc, k.r, k.h == fg);
    }
}
static void PaintMenu(HDC dc, RECT c) {
    skin.paintBg(dc, c, query);
    for (int i = 0; i < (int)items.size(); i++) {
        Item& it = items[i]; RECT r = it.r;
        if (i == hot) Fill(dc, r, skin.hot);
        bool tile = r.bottom - r.top > 50;
        if (tile) {
            RECT ic = {r.left, r.top, r.right, r.bottom - 22}, tx = {r.left + 2, ic.bottom, r.right - 2, r.bottom};
            if (it.icon) Icon(dc, it.icon, ic, 32);
            Text(dc, it.text, tx, DT_CENTER | DT_SINGLELINE);
        } else {
            if (it.icon) { RECT ic = {r.left + 4, r.top, r.left + 28, r.bottom}; Icon(dc, it.icon, ic, 20); }
            r.left += 34; Text(dc, it.text, r, DT_SINGLELINE | DT_VCENTER);
        }
    }
}
static void Buffered(HWND h, void (*fn)(HDC, RECT)) {
    PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT c; GetClientRect(h, &c);
    HDC m = CreateCompatibleDC(dc); HBITMAP b = CreateCompatibleBitmap(dc, c.right, c.bottom);
    HGDIOBJ ob = SelectObject(m, b), of = SelectObject(m, GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(m, TRANSPARENT); SetTextColor(m, RGB(240, 240, 240));
    fn(m, c); BitBlt(dc, 0, 0, c.right, c.bottom, m, 0, 0, SRCCOPY);
    SelectObject(m, of); SelectObject(m, ob); DeleteObject(b); DeleteDC(m); EndPaint(h, &ps);
}

static void Popup(POINT p, HWND target) {
    HMENU m = CreatePopupMenu();
    if (target) { AppendMenuW(m, 0, 1, L"Thu nhỏ"); AppendMenuW(m, 0, 2, L"Phóng to"); AppendMenuW(m, 0, 3, L"Đóng"); }
    else { AppendMenuW(m, 0, 4, L"Task Manager"); AppendMenuW(m, 0, 5, L"Command Prompt"); AppendMenuW(m, 0, 6, L"Thoát shell (fallback)"); }
    SetForegroundWindow(bar);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_BOTTOMALIGN, p.x, p.y, 0, bar, 0);
    DestroyMenu(m);
    if (c == 1) ShowWindow(target, SW_MINIMIZE);
    if (c == 2) ShowWindow(target, SW_MAXIMIZE);
    if (c == 3) PostMessageW(target, WM_CLOSE, 0, 0);
    if (c == 4) Run(L"taskmgr.exe");
    if (c == 5) Run(L"cmd.exe");
    if (c == 6) { SystemParametersInfoW(SPI_SETWORKAREA, 0, 0, SPIF_SENDCHANGE); DestroyWindow(bar); Fallback(); }
}

static LRESULT CALLBACK BarProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}, s = p;
    if (shellMsg && m == shellMsg) { Refresh(); return 0; }
    switch (m) {
    case WM_PAINT: Buffered(h, PaintBar); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: Refresh(); return 0;
    case WM_HOTKEY: ToggleMenu(); return 0;
    case WM_COPYDATA: return OnTray((COPYDATASTRUCT*)l);
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_LBUTTONDBLCLK:
        ClientToScreen(h, &s);
        for (auto t : trays) if (PtInRect(&t.r, p)) { TrayClick(t, m, s); return 0; }
        if (PtInRect(&startR, p)) { if (m == WM_LBUTTONUP) ToggleMenu(); else if (m == WM_RBUTTONUP) Popup(s, 0); return 0; }
        for (auto k : tasks) if (PtInRect(&k.r, p)) {
            if (m == WM_RBUTTONUP) Popup(s, k.h);
            else if (k.h == GetForegroundWindow()) ShowWindow(k.h, SW_MINIMIZE);
            else { if (IsIconic(k.h)) ShowWindow(k.h, SW_RESTORE); SetForegroundWindow(k.h); }
            Refresh(); return 0;
        }
        if (m == WM_RBUTTONUP) Popup(s, 0);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static LRESULT CALLBACK MenuProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static int scroll;
    POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_PAINT: Buffered(h, PaintMenu); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) { POINT c; GetCursorPos(&c); if (WindowFromPoint(c) != bar) ShowWindow(h, SW_HIDE); }
        return 0;
    case WM_MOUSEMOVE: case WM_LBUTTONUP:
        for (int i = 0; i < (int)items.size(); i++) if (PtInRect(&items[i].r, p)) {
            if (m == WM_LBUTTONUP) Launch(items[i]);
            else if (hot != i) { hot = i; InvalidateRect(h, 0, FALSE); }
            break;
        }
        return 0;
    case WM_CHAR:
        if (w == VK_ESCAPE) ShowWindow(h, SW_HIDE);
        else if (skin.search) {
            if (w == VK_RETURN) { if (!query.empty() && !items.empty()) Launch(items[0]); return 0; }
            if (w == VK_BACK) { if (!query.empty()) query.pop_back(); }
            else if (w >= 32) query += (wchar_t)w;
            Relayout();
        }
        return 0;
    case WM_MOUSEWHEEL:  // cuộn danh sách app (xoay vòng)
        if (apps.size() > 1) {
            scroll = GET_WHEEL_DELTA_WPARAM(w) < 0 ? 1 : (int)apps.size() - 1;
            std::rotate(apps.begin(), apps.begin() + scroll, apps.end()); Relayout();
        }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR cmd, int) {
    std::wstring a = cmd;
    // Lời gọi "explorer.exe <đường dẫn>" được chuyển cho bản gốc
    if (!a.empty() && a != L"--fallback") { Run(SelfDir() + L"explorer_orig.exe", a); return 0; }
    bool safe = a == L"--fallback";
    CreateMutexW(0, TRUE, L"PocketShell");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    if (CrashLoop()) { Fallback(); return 1; }
    SetUnhandledExceptionFilter(Crash);
    SetProcessDPIAware();
    CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    skin.init();
    WNDCLASSW wc = {}; wc.hInstance = hi; wc.hCursor = LoadCursorW(0, (LPCWSTR)IDC_ARROW);
    wc.style = CS_DBLCLKS; wc.lpfnWndProc = BarProc; wc.lpszClassName = L"Shell_TrayWnd"; RegisterClassW(&wc);
    wc.style = 0; wc.lpfnWndProc = MenuProc; wc.lpszClassName = L"PocketMenu"; RegisterClassW(&wc);
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    bar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"Shell_TrayWnd", L"", WS_POPUP | WS_VISIBLE, 0, sh - skin.barH, sw, skin.barH, 0, 0, hi, 0);
    menu = CreateWindowExW(WS_EX_TOOLWINDOW, L"PocketMenu", L"", WS_POPUP, 0, 0, 0, 0, 0, 0, hi, 0);
    if (!bar || !menu) { Fallback(); return 1; }
    if (safe) Run(L"taskmgr.exe");
    RECT wa = {0, 0, sw, sh - skin.barH}; SystemParametersInfoW(SPI_SETWORKAREA, 0, &wa, SPIF_SENDCHANGE);
    if (RegisterShellHookWindow(bar)) shellMsg = RegisterWindowMessageW(L"SHELLHOOK");
    RegisterHotKey(bar, 1, MOD_CONTROL, VK_ESCAPE);
    SetTimer(bar, 1, 1000, 0);
    PostMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0);
    Refresh();
    MSG msg; while (GetMessageW(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
