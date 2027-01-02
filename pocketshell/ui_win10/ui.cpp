#include "../core/core.h"
static void Init() {}
static void Start(HDC dc, RECT r) {
    int x = (r.left + r.right) / 2 - 9, y = (r.top + r.bottom) / 2;
    SetDCBrushColor(dc, RGB(255, 255, 255));
    HGDIOBJ b = SelectObject(dc, GetStockObject(DC_BRUSH)), p = SelectObject(dc, GetStockObject(NULL_PEN));
    POINT q[4][4] = {{{x, y - 7}, {x + 8, y - 8}, {x + 8, y}, {x, y}}, {{x + 9, y - 8}, {x + 19, y - 10}, {x + 19, y}, {x + 9, y}},
                     {{x, y + 1}, {x + 8, y + 1}, {x + 8, y + 9}, {x, y + 8}}, {{x + 9, y + 1}, {x + 19, y + 1}, {x + 19, y + 11}, {x + 9, y + 9}}};
    for (auto& k : q) Polygon(dc, k, 4);
    SelectObject(dc, b); SelectObject(dc, p);
}
static void Running(HDC dc, RECT r, bool active) {
    RECT u = {r.left + (active ? 0 : 6), r.bottom - 2, r.right - (active ? 0 : 6), r.bottom};
    Fill(dc, u, skin.accent);
}
static void Layout(std::vector<Item>& v, const std::vector<App>& all, const std::vector<App>& pin, const std::wstring&) {
    int y = 8, bottom = skin.menuH;
    int sh = GetSystemMetrics(SM_CYSCREEN) - skin.barH; if (sh < bottom) bottom = sh;
    for (auto& a : all) { if (y + 30 > bottom - 136) break; v.push_back({{4, y, 250, y + 30}, a.name, a.icon, a.path, L""}); y += 30; }
    const wchar_t* sys[][3] = {{L"Control Panel", L"control.exe", L""}, {L"Task Manager", L"taskmgr.exe", L""},
        {L"Command Prompt", L"cmd.exe", L""}, {L"Tắt máy", L"shutdown.exe", L"/s /t 0"}};
    y = bottom - 128;
    for (auto& s : sys) { v.push_back({{4, y, 250, y + 30}, s[0], 0, s[1], s[2]}); y += 30; }
    const std::vector<App>& src = pin.empty() ? all : pin;
    for (size_t i = 0; i < src.size() && i < 12; i++) {
        int x = 262 + (int)(i % 3) * 86, ty = 8 + (int)(i / 3) * 80;
        v.push_back({{x, ty, x + 82, ty + 76}, src[i].name, src[i].icon, src[i].path, L""});
    }
}
static void Bg(HDC dc, RECT c, const std::wstring&) {
    Fill(dc, c, skin.menu);
    SetDCBrushColor(dc, RGB(70, 70, 70)); FrameRect(dc, &c, (HBRUSH)GetStockObject(DC_BRUSH));
    RECT s = {255, 8, 256, c.bottom - 8}; Fill(dc, s, RGB(70, 70, 70));
}
static void Shape(HWND) {}
extern const Skin skin = {40, 48, 524, 480, false, false, RGB(20, 20, 20), RGB(32, 32, 32), RGB(64, 64, 64), RGB(0, 120, 215),
                          Init, Start, Running, Layout, Bg, Shape};
