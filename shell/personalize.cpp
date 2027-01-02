// Personalization panel: desktop background (Picture / Solid color / Slideshow) and Windows accent color
// (Default / Follow Android Material You / preset swatches).
#include "personalize.hpp"

#include "canvas.hpp"
#include "taskbar.hpp"
#include "texts.hpp"
#include "ui.hpp"
#include "wallpaper.hpp"

#include <commdlg.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <algorithm>
#include <string>
#include <vector>

using ui::px;

namespace personalize {

static HWND g_window;
static bool g_shown;
static int g_hover = -1;

// Curated Windows 11 desktop solid background presets (2 rows x 6).
static constexpr COLORREF kSolidSwatches[12] = {
    RGB(24, 24, 28),   RGB(32, 58, 92),   RGB(16, 82, 82),   RGB(28, 78, 52),
    RGB(76, 46, 36),   RGB(92, 30, 50),   RGB(64, 42, 92),   RGB(56, 68, 82),
    RGB(116, 98, 76),  RGB(76, 108, 94),  RGB(44, 110, 168), RGB(0, 128, 128),
};

// Curated Windows 11 accent colour presets (2 rows x 6).
static constexpr COLORREF kAccentSwatches[12] = {
    RGB(0, 120, 212),  RGB(0, 153, 188),  RGB(0, 178, 148),  RGB(16, 137, 62),
    RGB(118, 185, 0),  RGB(255, 185, 0),  RGB(247, 99, 12),  RGB(231, 72, 86),
    RGB(232, 17, 35),  RGB(227, 0, 140),  RGB(136, 23, 152), RGB(116, 77, 169),
};

static constexpr int kIntervals[4] = {1, 5, 15, 30};

enum HitId {
    kClose = 0,
    kModePicture = 1, kModeSolid = 2, kModeSlideshow = 3,
    kPickPicture = 4, kPickFolder = 5, kNextSlide = 6,
    kIntervalBase = 10,  // 10..13
    kSolidBase = 20,     // 20..31
    kAccentDefault = 40, kAccentAndroid = 41,
    kAccentBase = 50,    // 50..61
};

struct Hit {
    int id;
    RECT r;
};

struct Layout {
    int w = 0, h = 0;
    int y_bg_label = 0, y_bg_body = 0, y_acc_sep = 0, y_acc_label = 0;
    RECT info_box{};
    std::vector<Hit> hits;
};

static Layout compute_layout() {
    const RECT work = ui::work_area();
    Layout l;
    l.w = std::min<int>(px(384), work.right - work.left - 2 * px(12));
    const int pad = px(14), right = l.w - pad;
    int y = px(48);

    l.hits.push_back({kClose, {l.w - px(42), px(8), l.w - px(10), px(38)}});

    // Section 1: Background
    l.y_bg_label = y;
    y += px(22);
    const int seg_gap = px(6), seg_w = (right - pad - 2 * seg_gap) / 3, seg_h = px(30);
    for (int i = 0; i < 3; ++i)
        l.hits.push_back({kModePicture + i, {pad + i * (seg_w + seg_gap), y, pad + i * (seg_w + seg_gap) + seg_w, y + seg_h}});
    y += seg_h + px(10);
    l.y_bg_body = y;

    const wallpaper::Mode m = wallpaper::mode();
    if (m == wallpaper::Mode::Picture) {
        l.info_box = {pad, y, right, y + px(26)};
        y += px(30);
        l.hits.push_back({kPickPicture, {pad, y, right, y + px(34)}});
        y += px(42);
    } else if (m == wallpaper::Mode::Solid) {
        const int cols = 6, gap = px(6), sw = (right - pad - (cols - 1) * gap) / cols, sh = px(30);
        for (int i = 0; i < 12; ++i) {
            int col = i % cols, row = i / cols;
            int x0 = pad + col * (sw + gap), y0 = y + row * (sh + gap);
            l.hits.push_back({kSolidBase + i, {x0, y0, x0 + sw, y0 + sh}});
        }
        y += 2 * sh + gap + px(10);
    } else {
        l.info_box = {pad, y, right, y + px(24)};
        y += px(28);
        const int bw = (right - pad - px(8)) / 2;
        l.hits.push_back({kPickFolder, {pad, y, pad + bw, y + px(32)}});
        l.hits.push_back({kNextSlide, {pad + bw + px(8), y, right, y + px(32)}});
        y += px(38);
        const int iw = (right - pad - 3 * px(6)) / 4;
        for (int i = 0; i < 4; ++i)
            l.hits.push_back({kIntervalBase + i, {pad + i * (iw + px(6)), y, pad + i * (iw + px(6)) + iw, y + px(28)}});
        y += px(36);
    }

    // Section 2: Accent color
    l.y_acc_sep = y;
    y += px(8);
    l.y_acc_label = y;
    y += px(22);

    const bool has_android = ui::android_accent() != CLR_INVALID;
    if (has_android) {
        const int bw = (right - pad - px(6)) / 2;
        l.hits.push_back({kAccentDefault, {pad, y, pad + bw, y + px(30)}});
        l.hits.push_back({kAccentAndroid, {pad + bw + px(6), y, right, y + px(30)}});
    } else {
        l.hits.push_back({kAccentDefault, {pad, y, right, y + px(30)}});
    }
    y += px(38);

    const int cols = 6, gap = px(6), sw = (right - pad - (cols - 1) * gap) / cols, sh = px(30);
    for (int i = 0; i < 12; ++i) {
        int col = i % cols, row = i / cols;
        int x0 = pad + col * (sw + gap), y0 = y + row * (sh + gap);
        l.hits.push_back({kAccentBase + i, {x0, y0, x0 + sw, y0 + sh}});
    }
    y += 2 * sh + gap + px(14);
    l.h = std::min<int>(y, work.bottom - work.top - 2 * px(8));
    return l;
}

static bool bright_color(COLORREF c) {
    return (GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114) > 145000;
}

static void draw_swatch(Canvas &c, RECT r, COLORREF col, bool sel, bool hover) {
    if (sel) {
        c.round(r, px(6), ui::kText);
        RECT in{r.left + px(2), r.top + px(2), r.right - px(2), r.bottom - px(2)};
        c.round(in, px(4), col);
        c.symbol(0xE73E, in, bright_color(col) ? RGB(16, 16, 16) : RGB(255, 255, 255), 11);
    } else {
        if (hover) c.round(r, px(6), ui::kBorder);
        RECT in{r.left + (hover ? px(1) : 0), r.top + (hover ? px(1) : 0), r.right - (hover ? px(1) : 0), r.bottom - (hover ? px(1) : 0)};
        c.round(in, px(5), col);
    }
}

static void draw() {
    if (!g_shown || !g_window) return;
    const Layout l = compute_layout();
    Canvas c(l.w, l.h);
    c.fill({0, 0, l.w, l.h}, ui::kPanel);

    auto find_rect = [&](int id) -> RECT {
        for (const Hit &h : l.hits)
            if (h.id == id) return h.r;
        return {};
    };

    // Header
    c.symbol(0xE771, {px(14), px(8), px(40), px(38)}, ui::kAccent, 15);
    c.text(text_of(Text::Personalize), {px(44), px(8), l.w - px(46), px(38)}, ui::kText, ui::font(14, true));
    RECT xr = find_rect(kClose);
    if (g_hover == kClose) c.round(xr, px(6), ui::kHover);
    c.symbol(0xE711, xr, ui::kText, 11);
    c.fill({0, px(44), l.w, px(45)}, ui::kBorder);

    // Background mode selector
    c.text(text_of(Text::Background), {px(14), l.y_bg_label, l.w - px(14), l.y_bg_label + px(20)}, ui::kFaint, ui::font(11, true));
    static const Text kModeLabels[3] = {Text::Picture, Text::SolidColor, Text::Slideshow};
    const wallpaper::Mode m = wallpaper::mode();
    for (int i = 0; i < 3; ++i) {
        const int id = kModePicture + i;
        RECT rr = find_rect(id);
        const bool sel = static_cast<int>(m) == i;
        c.round(rr, px(6), sel ? ui::kAccent : (g_hover == id ? ui::kHover : ui::kField));
        COLORREF fg = sel ? (bright_color(ui::kAccent) ? RGB(16, 16, 16) : RGB(255, 255, 255)) : ui::kText;
        c.text(text_of(kModeLabels[i]), {rr.left + px(4), rr.top, rr.right - px(4), rr.bottom}, fg, ui::font(11, sel), DT_CENTER);
    }

    if (m == wallpaper::Mode::Picture) {
        std::wstring p = wallpaper::picture_path();
        const wchar_t *fn = PathFindFileNameW(p.c_str());
        c.text(fn && *fn ? fn : p.c_str(), l.info_box, ui::kFaint, ui::font(11));
        RECT br = find_rect(kPickPicture);
        c.round(br, px(6), g_hover == kPickPicture ? ui::kHover : ui::kField);
        c.text(text_of(Text::ChoosePicture), br, ui::kText, ui::font(12), DT_CENTER);
    } else if (m == wallpaper::Mode::Solid) {
        const COLORREF cur = wallpaper::solid_color();
        for (int i = 0; i < 12; ++i)
            draw_swatch(c, find_rect(kSolidBase + i), kSolidSwatches[i], kSolidSwatches[i] == cur, g_hover == kSolidBase + i);
    } else {
        std::wstring folder = wallpaper::slideshow_folder();
        c.text(folder.c_str(), l.info_box, ui::kFaint, ui::font(11));
        RECT fr = find_rect(kPickFolder), nr = find_rect(kNextSlide);
        c.round(fr, px(6), g_hover == kPickFolder ? ui::kHover : ui::kField);
        c.text(text_of(Text::ChooseFolder), fr, ui::kText, ui::font(11), DT_CENTER);
        c.round(nr, px(6), g_hover == kNextSlide ? ui::kHover : ui::kField);
        c.text(text_of(Text::NextBackground), nr, ui::kText, ui::font(11), DT_CENTER);
        const int cur_min = wallpaper::slideshow_minutes();
        for (int i = 0; i < 4; ++i) {
            const int id = kIntervalBase + i;
            RECT ir = find_rect(id);
            const bool sel = cur_min == kIntervals[i];
            c.round(ir, px(6), sel ? ui::kAccent : (g_hover == id ? ui::kHover : ui::kField));
            wchar_t buf[32];
            wsprintfW(buf, L"%d %s", kIntervals[i], text_of(Text::MinutesShort));
            COLORREF fg = sel ? (bright_color(ui::kAccent) ? RGB(16, 16, 16) : RGB(255, 255, 255)) : ui::kText;
            c.text(buf, ir, fg, ui::font(11, sel), DT_CENTER);
        }
    }

    // Accent color section
    c.fill({px(14), l.y_acc_sep, l.w - px(14), l.y_acc_sep + 1}, ui::kBorder);
    c.text(text_of(Text::AccentColor), {px(14), l.y_acc_label, l.w - px(14), l.y_acc_label + px(20)}, ui::kFaint, ui::font(11, true));

    const ui::AccentMode am = ui::accent_mode();
    {
        RECT dr = find_rect(kAccentDefault);
        const bool sel = am == ui::AccentMode::Default;
        c.round(dr, px(6), sel ? ui::kAccent : (g_hover == kAccentDefault ? ui::kHover : ui::kField));
        COLORREF fg = sel ? (bright_color(ui::kAccent) ? RGB(16, 16, 16) : RGB(255, 255, 255)) : ui::kText;
        c.text(text_of(Text::AccentDefault), dr, fg, ui::font(11, sel), DT_CENTER);
    }
    if (const COLORREF ac = ui::android_accent(); ac != CLR_INVALID) {
        RECT ar = find_rect(kAccentAndroid);
        const bool sel = am == ui::AccentMode::Android;
        c.round(ar, px(6), sel ? ac : (g_hover == kAccentAndroid ? ui::kHover : ui::kField));
        if (!sel) c.round({ar.left + px(8), (ar.top + ar.bottom - px(12)) / 2, ar.left + px(20), (ar.top + ar.bottom + px(12)) / 2}, px(6), ac);
        COLORREF fg = sel ? (bright_color(ac) ? RGB(16, 16, 16) : RGB(255, 255, 255)) : ui::kText;
        c.text(text_of(Text::FollowAndroid), {ar.left + (sel ? px(6) : px(24)), ar.top, ar.right - px(6), ar.bottom}, fg, ui::font(11, sel), DT_CENTER);
    }

    const COLORREF cur_acc = ui::custom_accent();
    for (int i = 0; i < 12; ++i)
        draw_swatch(c, find_rect(kAccentBase + i), kAccentSwatches[i],
                    am == ui::AccentMode::Custom && kAccentSwatches[i] == cur_acc, g_hover == kAccentBase + i);

    c.panel(px(8), ui::kBorder);
    const RECT work = ui::work_area();
    int x = (work.left + work.right - l.w) / 2;
    int y = std::max<int>(work.top + px(8), work.bottom - l.h - px(12));
    c.show(g_window, x, y);
}

static std::wstring pick_picture_file() {
    HMODULE mod = LoadLibraryW(L"comdlg32.dll");
    if (!mod) return L"";
    using GetOpenFn = BOOL(WINAPI *)(LPOPENFILENAMEW);
    auto fn = reinterpret_cast<GetOpenFn>(GetProcAddress(mod, "GetOpenFileNameW"));
    std::wstring result;
    if (fn) {
        wchar_t file[MAX_PATH] = L"";
        wchar_t init_dir[MAX_PATH] = L"";
        ExpandEnvironmentStringsW(L"%SystemRoot%\\Web\\Wallpaper", init_dir, MAX_PATH);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof ofn;
        ofn.hwndOwner = g_window;
        ofn.lpstrFilter = L"Images (*.jpg;*.png;*.bmp)\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff\0All Files\0*.*\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrInitialDir = init_dir;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (fn(&ofn)) result = file;
    }
    FreeLibrary(mod);
    return result;
}

static std::wstring pick_folder() {
    BROWSEINFOW bi{};
    bi.hwndOwner = g_window;
    bi.lpszTitle = text_of(Text::ChooseFolder);
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return L"";
    wchar_t path[MAX_PATH] = L"";
    std::wstring out = SHGetPathFromIDListW(pidl, path) ? path : L"";
    CoTaskMemFree(pidl);
    return out;
}

static void click_hit(int id) {
    if (id == kClose) return hide();
    if (id == kModePicture) {
        wallpaper::set_picture(nullptr);
        return draw();
    }
    if (id == kModeSolid) {
        wallpaper::set_solid(wallpaper::solid_color());
        return draw();
    }
    if (id == kModeSlideshow) {
        wallpaper::set_slideshow(nullptr, wallpaper::slideshow_minutes());
        return draw();
    }
    if (id == kPickPicture) {
        hide();
        if (std::wstring p = pick_picture_file(); !p.empty()) wallpaper::set_picture(p.c_str());
        show();
        return;
    }
    if (id == kPickFolder) {
        hide();
        if (std::wstring f = pick_folder(); !f.empty()) wallpaper::set_slideshow(f.c_str(), wallpaper::slideshow_minutes());
        show();
        return;
    }
    if (id == kNextSlide) {
        wallpaper::next_slide();
        return draw();
    }
    if (id >= kIntervalBase && id < kIntervalBase + 4) {
        wallpaper::set_slideshow(nullptr, kIntervals[id - kIntervalBase]);
        return draw();
    }
    if (id >= kSolidBase && id < kSolidBase + 12) {
        wallpaper::set_solid(kSolidSwatches[id - kSolidBase]);
        return draw();
    }
    if (id == kAccentDefault) {
        ui::set_accent(ui::AccentMode::Default, ui::custom_accent());
        taskbar::changed();
        return draw();
    }
    if (id == kAccentAndroid) {
        ui::set_accent(ui::AccentMode::Android, ui::custom_accent());
        taskbar::changed();
        return draw();
    }
    if (id >= kAccentBase && id < kAccentBase + 12) {
        ui::set_accent(ui::AccentMode::Custom, kAccentSwatches[id - kAccentBase]);
        taskbar::changed();
        return draw();
    }
}

static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_shown) hide();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) hide();
            return 0;
        case WM_MOUSEMOVE: {
            const Layout l = compute_layout();
            int hov = -1;
            for (const Hit &h : l.hits)
                if (PtInRect(&h.r, p)) { hov = h.id; break; }
            if (hov != g_hover) {
                g_hover = hov;
                draw();
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_hover != -1) {
                g_hover = -1;
                draw();
            }
            return 0;
        case WM_LBUTTONUP: {
            const Layout l = compute_layout();
            for (const Hit &h : l.hits)
                if (PtInRect(&h.r, p)) { click_hit(h.id); return 0; }
            return 0;
        }
        case WM_CLOSE: hide(); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

void init() {
    g_window = ui::popup(L"PntPersonalize", proc);
}

void show() {
    if (!g_window) return;
    g_shown = true;
    g_hover = -1;
    draw();
    ShowWindow(g_window, SW_SHOW);
    SetForegroundWindow(g_window);
}

void hide() {
    if (!g_shown) return;
    g_shown = false;
    g_hover = -1;
    if (g_window) ShowWindow(g_window, SW_HIDE);
}

bool shown() { return g_shown; }

void fit() {
    if (g_shown) draw();
}

}  // namespace personalize
