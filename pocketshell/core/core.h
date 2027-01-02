#pragma once
#include <windows.h>
#include <string>
#include <vector>
struct App { std::wstring name, path; HICON icon; };
struct Item { RECT r; std::wstring text; HICON icon; std::wstring cmd, args; };
struct Skin {
    int barH, btnW, menuW, menuH; bool centered, search; COLORREF bar, menu, hot, accent;
    void (*init)();
    void (*drawStart)(HDC, RECT);
    void (*drawRunning)(HDC, RECT, bool active);
    void (*layout)(std::vector<Item>&, const std::vector<App>& all, const std::vector<App>& pinned, const std::wstring& query);
    void (*paintBg)(HDC, RECT, const std::wstring& query);
    void (*shape)(HWND);
};
extern const Skin skin;
inline void Fill(HDC dc, RECT r, COLORREF c) { SetDCBrushColor(dc, c); FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH)); }
