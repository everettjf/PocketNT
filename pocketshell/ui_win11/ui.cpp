#include "../core/core.h"
#include <objidl.h>
#include <gdiplus.h>
#include <shlwapi.h>
using namespace Gdiplus;
static void Init() { static ULONG_PTR t; GdiplusStartupInput in; GdiplusStartup(&t, &in, 0); }
static void Round(HDC dc, int x, int y, int w, int h, int d, COLORREF c) {
    Graphics g(dc); g.SetSmoothingMode(SmoothingModeAntiAlias);
    GraphicsPath p; p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90); p.CloseFigure();
    SolidBrush b(Color(GetRValue(c), GetGValue(c), GetBValue(c))); g.FillPath(&b, &p);
}
static void Start(HDC dc, RECT r) {
    int x = (r.left + r.right) / 2 - 10, y = (r.top + r.bottom) / 2 - 10;
    for (int i = 0; i < 4; i++) { RECT q = {x + (i % 2) * 11, y + (i / 2) * 11, 0, 0}; q.right = q.left + 10; q.bottom = q.top + 10; Fill(dc, q, skin.accent); }
}
static void Running(HDC dc, RECT r, bool active) {
    int w = active ? 18 : 8;
    Round(dc, (r.left + r.right - w) / 2, r.bottom - 5, w, 4, 4, active ? skin.accent : RGB(150, 150, 150));
}
static void Layout(std::vector<Item>& v, const std::vector<App>& all, const std::vector<App>& pin, const std::wstring& q) {
    const std::vector<App>& src = (!q.empty() || pin.empty()) ? all : pin;
    int n = 0;
    for (auto& a : src) {
        if (!q.empty() && !StrStrIW(a.name.c_str(), q.c_str())) continue;
        int x = 20 + (n % 5) * 92, y = 68 + (n / 5) * 82;
        if (y + 78 > skin.menuH - 48 || y + 78 > GetSystemMetrics(SM_CYSCREEN) - skin.barH - 48) break;
        v.push_back({{x, y, x + 88, y + 78}, a.name, a.icon, a.path, L""}); n++;
    }
    int y = GetSystemMetrics(SM_CYSCREEN) - skin.barH; if (y > skin.menuH) y = skin.menuH; y -= 40;
    v.push_back({{20, y, 180, y + 30}, L"Task Manager", 0, L"taskmgr.exe", L""});
    v.push_back({{184, y, 344, y + 30}, L"Control Panel", 0, L"control.exe", L""});
    v.push_back({{348, y, 480, y + 30}, L"Tắt máy", 0, L"shutdown.exe", L"/s /t 0"});
}
static void Bg(HDC dc, RECT c, const std::wstring& q) {
    Fill(dc, c, skin.menu);
    Round(dc, 20, 16, c.right - 40, 36, 18, RGB(55, 55, 55));
    RECT r = {36, 16, c.right - 36, 52};
    DrawTextW(dc, q.empty() ? L"Nhập để tìm ứng dụng..." : q.c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}
static void Shape(HWND h) {
    RECT r; GetWindowRect(h, &r);
    SetWindowRgn(h, CreateRoundRectRgn(0, 0, r.right - r.left + 1, r.bottom - r.top + 1, 16, 16), TRUE);
}
extern const Skin skin = {48, 44, 500, 520, true, true, RGB(28, 28, 30), RGB(36, 36, 38), RGB(62, 62, 66), RGB(76, 194, 255),
                          Init, Start, Running, Layout, Bg, Shape};
