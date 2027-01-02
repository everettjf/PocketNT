#include "tools.hpp"

#include "status.hpp"
#include "taskbar.hpp"
#include "texts.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using ui::px;

namespace tools {

// ---- Emoji font & Unicode injection -------------------------------------------------------------

static HFONT emoji_font(int size) {
    static HFONT cached = nullptr;
    static int cached_px = 0;
    const int h = px(size);
    if (cached && cached_px == h) return cached;
    if (cached) DeleteObject(cached);
    LOGFONTW lf{};
    lf.lfHeight = -h;
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpyW(lf.lfFaceName, L"Segoe UI Emoji");
    cached = CreateFontIndirectW(&lf);
    cached_px = h;
    return cached;
}

static void type_unicode(const wchar_t *text) {
    if (!text || !text[0]) return;
    std::vector<INPUT> seq;
    for (const wchar_t *p = text; *p; ++p) {
        INPUT down{};
        down.type = INPUT_KEYBOARD;
        down.ki.wScan = static_cast<WORD>(*p);
        down.ki.dwFlags = KEYEVENTF_UNICODE;
        INPUT up = down;
        up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        seq.push_back(down);
        seq.push_back(up);
    }
    if (!seq.empty()) SendInput(static_cast<UINT>(seq.size()), seq.data(), sizeof(INPUT));
}

// ---- Emoji & more picker (WS_EX_NOACTIVATE so typing target keeps focus) ------------------------

static HWND g_emoji;
static bool g_emoji_shown;
static int g_emoji_tab = 0, g_emoji_hover = -1, g_emoji_tab_hover = -1;
static bool g_emoji_close_hot = false;
static ULONGLONG g_emoji_opened;
static constexpr UINT_PTR kEmojiSlide = 1;

static const wchar_t *kEmojiTabIcons[5] = {L"\U0001F600", L"\U0001F44D", L"\u2764", L"\U0001F4BB", L"^_^"};

static const wchar_t *kSmileys[] = {
    L"\U0001F600", L"\U0001F603", L"\U0001F604", L"\U0001F601", L"\U0001F606", L"\U0001F605", L"\U0001F923", L"\U0001F602",
    L"\U0001F642", L"\U0001F609", L"\U0001F60A", L"\U0001F60D", L"\U0001F618", L"\U0001F60E", L"\U0001F914", L"\U0001F610",
    L"\U0001F644", L"\U0001F60F", L"\U0001F622", L"\U0001F62D", L"\U0001F621", L"\U0001F631", L"\U0001F634", L"\U0001F92F",
    L"\U0001F973", L"\U0001F607", L"\U0001F929", L"\U0001F61C", L"\U0001F633", L"\U0001F97A", L"\U0001F62E", L"\U0001F47B",
};
static const wchar_t *kHands[] = {
    L"\U0001F44D", L"\U0001F44E", L"\U0001F44C", L"\u270C",     L"\U0001F91E", L"\U0001F918", L"\U0001F44B", L"\U0001F44F",
    L"\U0001F64C", L"\U0001F64F", L"\U0001F91D", L"\U0001F4AA", L"\U0001F448", L"\U0001F449", L"\U0001F446", L"\U0001F447",
    L"\u270B",     L"\U0001F590", L"\U0001F919", L"\u270D",     L"\U0001F440", L"\U0001F9E0", L"\U0001F468", L"\U0001F469",
};
static const wchar_t *kSymbols[] = {
    L"\u2764",     L"\U0001F9E1", L"\U0001F49B", L"\U0001F49A", L"\U0001F499", L"\U0001F49C", L"\U0001F525", L"\u2728",
    L"\u2B50",     L"\U0001F4AF", L"\u2705",     L"\u274C",     L"\u26A1",     L"\U0001F389", L"\U0001F3B5", L"\U0001F4A1",
    L"\u27A1",     L"\u2B05",     L"\u2B06",     L"\u2B07",     L"\u00A9",     L"\u00AE",     L"\u2122",     L"\u00B0",
    L"\u00B1",     L"\u00D7",     L"\u00F7",     L"\u20AC",     L"\u00A3",     L"\u00A5",     L"\u2022",     L"\u221E",
};
static const wchar_t *kObjects[] = {
    L"\U0001F4BB", L"\U0001F4F1", L"\u2328",     L"\U0001F5B1", L"\U0001F3AE", L"\U0001F3A7", L"\U0001F4F7", L"\U0001F4C1",
    L"\U0001F4CC", L"\U0001F512", L"\U0001F511", L"\U0001F514", L"\U0001F4E7", L"\U0001F4C5", L"\u23F0",     L"\U0001F680",
    L"\u2615",     L"\U0001F355", L"\U0001F382", L"\U0001F3C6", L"\u2600",     L"\U0001F319", L"\u2601",     L"\u2744",
};
static const wchar_t *kKaomoji[] = {
    L"( \u0361\u00B0 \u035C\u0296 \u0361\u00B0)", L"\u00AF\\_(\u30C4)_/\u00AF",
    L"(\u256F\u00B0\u25A1\u00B0)\u256F\uFE35 \u253B\u2501\u253B", L"\u252C\u2500\u252C\u30CE( \u00BA _ \u00BA\u30CE)",
    L"(\u3065\uFF61\u25D5\u203F\u203F\u25D5\uFF61)\u3065", L"\u0295\u2022\u1D25\u2022\u0294",
    L"(\u2267\u25BD\u2266)", L"(\u2022_\u2022)",
    L"(T_T)", L"(*^_^*)",
    L"(>_<)", L"(-_-;)",
};

static void current_emoji_list(const wchar_t *const *&items, int &count, int &cols) {
    switch (g_emoji_tab) {
        case 0: items = kSmileys; count = ARRAYSIZE(kSmileys); cols = 8; break;
        case 1: items = kHands; count = ARRAYSIZE(kHands); cols = 8; break;
        case 2: items = kSymbols; count = ARRAYSIZE(kSymbols); cols = 8; break;
        case 3: items = kObjects; count = ARRAYSIZE(kObjects); cols = 8; break;
        default: items = kKaomoji; count = ARRAYSIZE(kKaomoji); cols = 2; break;
    }
}

static int emoji_w() { return px(332); }
static int emoji_h() { return px(280); }
static RECT emoji_close_rect() { return {emoji_w() - px(36), px(8), emoji_w() - px(10), px(34)}; }
static RECT emoji_tab_rect(int i) {
    int x = px(12) + i * px(54);
    return {x, px(38), x + px(48), px(66)};
}
static RECT emoji_cell_rect(int idx, int cols) {
    const int pad = px(12), top = px(74);
    const int cw = (emoji_w() - 2 * pad) / cols;
    const int ch = cols == 2 ? px(32) : px(38);
    int r = idx / cols, c = idx % cols;
    return {pad + c * cw, top + r * ch, pad + (c + 1) * cw, top + (r + 1) * ch};
}

static POINT tray_tool_pos(int pw, int ph) {
    const RECT work = ui::work_area();
    const int gap = px(12);
    int x = work.right - gap - pw, y = work.bottom - gap - ph;
    x = std::clamp<int>(x, work.left + px(6), std::max<int>(work.left + px(6), work.right - pw - px(6)));
    y = std::clamp<int>(y, work.top + px(6), std::max<int>(work.top + px(6), work.bottom - ph - px(6)));
    return {x, y};
}

static void draw_emoji() {
    if (!g_emoji_shown || !g_emoji) return;
    const int w = emoji_w(), h = emoji_h();
    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);
    c.text(text_of(Text::EmojiPanel), {px(14), px(8), w - px(44), px(34)}, ui::kText, ui::font(13, true));
    RECT xr = emoji_close_rect();
    if (g_emoji_close_hot) c.round(xr, px(6), ui::kHover);
    c.symbol(0xE711, xr, ui::kText, 10);

    for (int i = 0; i < 5; ++i) {
        RECT tr = emoji_tab_rect(i);
        if (i == g_emoji_tab) c.round(tr, px(6), ui::kActive);
        else if (i == g_emoji_tab_hover) c.round(tr, px(6), ui::kHover);
        c.text(kEmojiTabIcons[i], tr, ui::kText, i == 4 ? ui::font(11) : emoji_font(14), DT_CENTER);
        if (i == g_emoji_tab) c.round({tr.left + px(8), tr.bottom - px(3), tr.right - px(8), tr.bottom}, px(1), ui::kAccent);
    }
    c.fill({px(10), px(70), w - px(10), px(71)}, ui::kBorder);

    const wchar_t *const *items = nullptr;
    int count = 0, cols = 8;
    current_emoji_list(items, count, cols);
    HFONT f = cols == 2 ? ui::font(11) : emoji_font(17);
    for (int i = 0; i < count; ++i) {
        RECT cr = emoji_cell_rect(i, cols);
        if (cr.bottom > h - px(6)) break;
        if (i == g_emoji_hover) c.round({cr.left + px(2), cr.top + px(2), cr.right - px(2), cr.bottom - px(2)}, px(6), ui::kHover);
        c.text(items[i], cr, ui::kText, f, DT_CENTER);
    }

    c.panel(px(8), ui::kBorder);
    POINT pt = tray_tool_pos(w, h);
    if (GetTickCount64() - g_emoji_opened < ui::kSlideTime) {
        ui::slide_panel(c, g_emoji, pt.x, pt.y + h + px(12), g_emoji_opened);
    } else {
        KillTimer(g_emoji, kEmojiSlide);
        c.show(g_emoji, pt.x, pt.y);
    }
}

bool emoji_shown() { return g_emoji_shown; }

void hide_emoji() {
    if (!g_emoji_shown) return;
    g_emoji_shown = false;
    g_emoji_hover = -1;
    g_emoji_tab_hover = -1;
    g_emoji_close_hot = false;
    if (g_emoji) {
        KillTimer(g_emoji, kEmojiSlide);
        ShowWindow(g_emoji, SW_HIDE);
    }
    taskbar::changed();
}

void toggle_emoji() {
    if (g_emoji_shown) return hide_emoji();
    g_emoji_shown = true;
    g_emoji_opened = GetTickCount64();
    g_emoji_hover = -1;
    g_emoji_tab_hover = -1;
    g_emoji_close_hot = false;
    draw_emoji();
    ShowWindow(g_emoji, SW_SHOWNOACTIVATE);
    SetTimer(g_emoji, kEmojiSlide, ui::kSlideTick, nullptr);
    taskbar::changed();
}

static LRESULT CALLBACK emoji_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            if (wp == kEmojiSlide && g_emoji_shown) draw_emoji();
            return 0;
        case WM_MOUSEMOVE: {
            RECT xr = emoji_close_rect();
            bool ch = PtInRect(&xr, p) != 0;
            int th = -1, eh = -1;
            for (int i = 0; i < 5; ++i) {
                RECT tr = emoji_tab_rect(i);
                if (PtInRect(&tr, p)) { th = i; break; }
            }
            const wchar_t *const *items = nullptr;
            int count = 0, cols = 8;
            current_emoji_list(items, count, cols);
            for (int i = 0; i < count; ++i) {
                RECT cr = emoji_cell_rect(i, cols);
                if (cr.bottom > emoji_h() - px(6)) break;
                if (PtInRect(&cr, p)) { eh = i; break; }
            }
            if (ch != g_emoji_close_hot || th != g_emoji_tab_hover || eh != g_emoji_hover) {
                g_emoji_close_hot = ch;
                g_emoji_tab_hover = th;
                g_emoji_hover = eh;
                draw_emoji();
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_emoji_close_hot || g_emoji_tab_hover != -1 || g_emoji_hover != -1) {
                g_emoji_close_hot = false;
                g_emoji_tab_hover = -1;
                g_emoji_hover = -1;
                draw_emoji();
            }
            return 0;
        case WM_LBUTTONUP: {
            RECT xr = emoji_close_rect();
            if (PtInRect(&xr, p)) return hide_emoji(), 0;
            for (int i = 0; i < 5; ++i) {
                RECT tr = emoji_tab_rect(i);
                if (PtInRect(&tr, p)) {
                    g_emoji_tab = i;
                    g_emoji_hover = -1;
                    draw_emoji();
                    return 0;
                }
            }
            const wchar_t *const *items = nullptr;
            int count = 0, cols = 8;
            current_emoji_list(items, count, cols);
            for (int i = 0; i < count; ++i) {
                RECT cr = emoji_cell_rect(i, cols);
                if (cr.bottom > emoji_h() - px(6)) break;
                if (PtInRect(&cr, p)) {
                    type_unicode(items[i]);
                    return 0;
                }
            }
            return 0;
        }
        case WM_CLOSE: hide_emoji(); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

// ---- Virtual Touchpad (draggable floating pad with live topmost cursor, L/R buttons & scroll) ---

static HWND g_pad, g_vptr;
static bool g_pad_shown;
static POINT g_pad_pos{-1, -1};
static POINT g_vcur{400, 300};
static int g_pad_mode = 0;  // 0: idle, 1: moving window, 2: moving virtual cursor, 3: scrolling
static POINT g_drag_origin{}, g_drag_last{};
static bool g_pad_moved = false;
static int g_pad_hot = 0;   // 1: close, 2: left btn, 3: right btn, 4: android mouse mode
static ULONGLONG g_pad_opened, g_last_tap_at, g_pad_down_at;
static HWND g_vhover_wnd = nullptr;
static bool g_pad_drag_lock = false, g_pad_hold_fired = false, g_btn_down_left = false, g_btn_down_right = false;
static bool g_tap1_pending = false, g_second_tap_pending = false, g_tap1_already_sent = false;
static constexpr UINT_PTR kPadSlide = 2, kPadHover = 3, kPadHold = 4, kPadTop = 5, kPadTapFlush = 6, kPadDragLock = 7;

static bool pt_in_poly(float x, float y, const float (*poly)[2], int n) {
    bool inside = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = poly[i][0], yi = poly[i][1], xj = poly[j][0], yj = poly[j][1];
        if (((yi > y) != (yj > y)) && (x < (xj - xi) * (y - yi) / (yj - yi) + xi)) inside = !inside;
    }
    return inside;
}

static float seg_dist(float x, float y, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    float t = len2 > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / len2, 0.f, 1.f) : 0.f;
    float px0 = ax + t * dx, py0 = ay + t * dy;
    return std::hypot(x - px0, y - py0);
}

static void update_vptr(bool pressed = false) {
    if (!g_vptr) return;
    if (!g_pad_shown) {
        ShowWindow(g_vptr, SW_HIDE);
        return;
    }
    const int sz = std::max(24, px(28));
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = sz;
    bi.bmiHeader.biHeight = -sz;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    uint32_t *bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void **>(&bits), nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bmp);
    if (bits) {
        // Classic Windows 11 pointer silhouette with tip at (1, 1), crisp dark border and subtle shadow.
        static constexpr float kArrow[7][2] = {
            {0.05f, 0.04f}, {0.05f, 0.78f}, {0.22f, 0.62f}, {0.35f, 0.91f},
            {0.46f, 0.86f}, {0.33f, 0.57f}, {0.58f, 0.57f},
        };
        const float s = static_cast<float>(sz) * (pressed ? 0.92f : 1.0f);
        float poly[7][2];
        for (int i = 0; i < 7; ++i) poly[i][0] = kArrow[i][0] * s, poly[i][1] = kArrow[i][1] * s;
        const float stroke = std::max(1.25f, px(12) / 10.0f);
        for (int y = 0; y < sz; ++y) {
            for (int x = 0; x < sz; ++x) {
                const float fx = x + 0.5f, fy = y + 0.5f;
                const bool in = pt_in_poly(fx, fy, poly, 7);
                float md = 1e9f;
                for (int i = 0, j = 6; i < 7; j = i++)
                    md = std::min(md, seg_dist(fx, fy, poly[j][0], poly[j][1], poly[i][0], poly[i][1]));
                if (in) {
                    const float edge = std::clamp(1.0f - (md / stroke), 0.f, 1.f);
                    const int v = static_cast<int>(255.0f - edge * 238.0f);
                    bits[y * sz + x] = 0xFF000000u | (static_cast<uint32_t>(v) << 16) | (static_cast<uint32_t>(v) << 8) | static_cast<uint32_t>(v);
                } else if (md < stroke + 0.8f) {
                    const float a = std::clamp((stroke + 0.5f - md), 0.f, 1.f);
                    const uint32_t aa = static_cast<uint32_t>(a * 255.0f + 0.5f);
                    const uint32_t c = static_cast<uint32_t>(18.0f * a + 0.5f);
                    bits[y * sz + x] = (aa << 24) | (c << 16) | (c << 8) | c;
                } else if (pt_in_poly(fx - 1.5f, fy - 1.8f, poly, 7)) {
                    bits[y * sz + x] = 0x38000000u;  // soft drop shadow
                } else {
                    bits[y * sz + x] = 0;
                }
            }
        }
    }
    POINT dst{std::max<int>(0, g_vcur.x - 1), std::max<int>(0, g_vcur.y - 1)}, src{0, 0};
    SIZE size{sz, sz};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(g_vptr, nullptr, &dst, &size, dc, &src, 0, &bf, ULW_ALPHA);
    SetWindowPos(g_vptr, HWND_TOPMOST, dst.x, dst.y, sz, sz, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static void move_vptr() {
    if (!g_vptr || !g_pad_shown) return;
    SetWindowPos(g_vptr, HWND_TOPMOST, std::max<int>(0, g_vcur.x - 1), std::max<int>(0, g_vcur.y - 1), 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static int pad_w() { return px(308); }
static int pad_h() { return px(236); }
static RECT pad_header() { return {0, 0, pad_w(), px(32)}; }
static RECT pad_close() { return {pad_w() - px(34), px(4), pad_w() - px(6), px(28)}; }
static RECT pad_android_btn() { return status::has_android() ? RECT{pad_w() - px(70), px(4), pad_w() - px(38), px(28)} : RECT{}; }
static RECT pad_surface() { return {px(10), px(38), pad_w() - px(38), pad_h() - px(48)}; }
static RECT pad_scroll() { return {pad_w() - px(32), px(38), pad_w() - px(10), pad_h() - px(48)}; }
static RECT pad_left_btn() { return {px(10), pad_h() - px(42), pad_w() / 2 - px(3), pad_h() - px(10)}; }
static RECT pad_right_btn() { return {pad_w() / 2 + px(3), pad_h() - px(42), pad_w() - px(10), pad_h() - px(10)}; }

static void sync_real_cursor(bool send_move) {
    SetCursorPos(g_vcur.x, g_vcur.y);
    if (send_move) {
        const int sw = std::max(1, GetSystemMetrics(SM_CXSCREEN)), sh = std::max(1, GetSystemMetrics(SM_CYSCREEN));
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
        in.mi.dx = std::clamp<LONG>(static_cast<LONG>((static_cast<long long>(g_vcur.x) * 65536 + sw - 1) / sw), 0, 65535);
        in.mi.dy = std::clamp<LONG>(static_cast<LONG>((static_cast<long long>(g_vcur.y) * 65536 + sh - 1) / sh), 0, 65535);
        SendInput(1, &in, sizeof(INPUT));
    }
    if (g_pad_shown) move_vptr();
}

static HWND window_at_vcur() {
    HWND hit = WindowFromPoint(g_vcur);
    if (hit == g_pad || hit == g_vptr) return nullptr;
    return hit;
}

static void forward_vcur_hover(bool as_hover_event) {
    HWND target = window_at_vcur();
    if (target != g_vhover_wnd) {
        if (g_vhover_wnd && IsWindow(g_vhover_wnd)) PostMessageW(g_vhover_wnd, WM_MOUSELEAVE, 0, 0);
        g_vhover_wnd = target;
    }
    if (!target || !IsWindow(target)) return;
    POINT cp = g_vcur;
    ScreenToClient(target, &cp);
    PostMessageW(target, as_hover_event ? WM_MOUSEHOVER : WM_MOUSEMOVE, 0, MAKELPARAM(cp.x, cp.y));
}

#ifndef WM_MOUSEHWHEEL
#define WM_MOUSEHWHEEL 0x020E
#endif
#ifndef MOUSEEVENTF_HWHEEL
#define MOUSEEVENTF_HWHEEL 0x01000
#endif

static bool vcur_on_pad() {
    if (!g_pad || !g_pad_shown) return false;
    RECT r{};
    return GetWindowRect(g_pad, &r) && PtInRect(&r, g_vcur);
}

static void send_button(bool right, bool down) {
    if (down && vcur_on_pad()) return;
    SetCursorPos(g_vcur.x, g_vcur.y);
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = right ? (down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP)
                          : (down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
    SendInput(1, &in, sizeof(INPUT));
    if (g_pad_shown) update_vptr(down);
}

static void send_click(bool right) {
    if (vcur_on_pad()) return;
    SetCursorPos(g_vcur.x, g_vcur.y);
    INPUT in[2]{};
    in[0].type = INPUT_MOUSE;
    in[0].mi.dwFlags = right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
    in[1].type = INPUT_MOUSE;
    in[1].mi.dwFlags = right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
    SendInput(2, in, sizeof(INPUT));
    if (g_pad_shown) update_vptr(false);
}

static void send_wheel(int delta) {
    if (!delta || vcur_on_pad()) return;
    SetCursorPos(g_vcur.x, g_vcur.y);
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_WHEEL;
    in.mi.mouseData = static_cast<DWORD>(delta);
    SendInput(1, &in, sizeof(INPUT));
    if (g_pad_shown) move_vptr();
}

static void send_hwheel(int delta) {
    if (!delta || vcur_on_pad()) return;
    SetCursorPos(g_vcur.x, g_vcur.y);
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_HWHEEL;
    in.mi.mouseData = static_cast<DWORD>(delta);
    SendInput(1, &in, sizeof(INPUT));
    if (g_pad_shown) move_vptr();
}

static void draw_pad() {
    if (!g_pad_shown || !g_pad) return;
    const int w = pad_w(), h = pad_h();
    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);

    c.symbol(0xEFA5, {px(10), px(4), px(34), px(28)}, ui::kAccent, 13);
    c.text(text_of(Text::VirtualTouchpad), {px(36), px(4), w - px(74), px(28)}, ui::kText, ui::font(12, true));
    if (status::has_android()) {
        RECT ab = pad_android_btn();
        if (g_pad_hot == 4) c.round(ab, px(4), ui::kHover);
        c.symbol(0xE962, ab, ui::kText, 12);
    }
    RECT xr = pad_close();
    if (g_pad_hot == 1) c.round(xr, px(4), RGB(196, 43, 28));
    c.symbol(0xE711, xr, g_pad_hot == 1 ? RGB(255, 255, 255) : ui::kText, 10);

    RECT surf = pad_surface();
    c.round(surf, px(6), ui::kField);
    // Draw live screen-position dot inside the touchpad surface.
    const int sw = std::max(1, GetSystemMetrics(SM_CXSCREEN)), sh = std::max(1, GetSystemMetrics(SM_CYSCREEN));
    int dot_x = surf.left + px(8) + MulDiv(g_vcur.x, (surf.right - surf.left) - px(16), sw);
    int dot_y = surf.top + px(8) + MulDiv(g_vcur.y, (surf.bottom - surf.top) - px(16), sh);
    c.round({dot_x - px(4), dot_y - px(4), dot_x + px(4), dot_y + px(4)}, px(4), ui::kAccent);

    RECT sc = pad_scroll();
    c.round(sc, px(6), ui::kHover, 140);
    c.symbol(0xE70E, {sc.left, sc.top + px(4), sc.right, sc.top + px(24)}, ui::kFaint, 9);
    c.symbol(0xE70D, {sc.left, sc.bottom - px(24), sc.right, sc.bottom - px(4)}, ui::kFaint, 9);

    RECT lb = pad_left_btn(), rb = pad_right_btn();
    c.round(lb, px(6), g_pad_hot == 2 ? ui::kActive : ui::kHover);
    c.round(rb, px(6), g_pad_hot == 3 ? ui::kActive : ui::kHover);
    c.text(text_of(Text::LeftClick), lb, ui::kText, ui::font(11), DT_CENTER);
    c.text(text_of(Text::RightClick), rb, ui::kText, ui::font(11), DT_CENTER);

    c.panel(px(8), ui::kBorder);
    RECT work = ui::work_area();
    if (g_pad_pos.x < 0) {
        g_pad_pos = tray_tool_pos(w, h);
    } else {
        g_pad_pos.x = std::clamp<int>(g_pad_pos.x, work.left + px(4), std::max<int>(work.left + px(4), work.right - w - px(4)));
        g_pad_pos.y = std::clamp<int>(g_pad_pos.y, work.top + px(4), std::max<int>(work.top + px(4), work.bottom - h - px(4)));
    }
    if (GetTickCount64() - g_pad_opened < ui::kSlideTime) {
        ui::slide_panel(c, g_pad, g_pad_pos.x, g_pad_pos.y + h + px(12), g_pad_opened);
    } else {
        KillTimer(g_pad, kPadSlide);
        c.show(g_pad, g_pad_pos.x, g_pad_pos.y);
    }
    move_vptr();
}

bool touchpad_shown() { return g_pad_shown; }

void hide_touchpad() {
    if (!g_pad_shown) return;
    if (g_pad_drag_lock || g_btn_down_left) send_button(false, false);
    if (g_btn_down_right) send_button(true, false);
    g_pad_drag_lock = g_pad_hold_fired = g_btn_down_left = g_btn_down_right = false;
    g_tap1_pending = g_second_tap_pending = g_tap1_already_sent = false;
    g_last_tap_at = 0;
    g_pad_shown = false;
    g_pad_mode = 0;
    g_pad_hot = 0;
    if (g_vhover_wnd && IsWindow(g_vhover_wnd)) PostMessageW(g_vhover_wnd, WM_MOUSELEAVE, 0, 0);
    g_vhover_wnd = nullptr;
    if (g_pad) {
        KillTimer(g_pad, kPadSlide);
        KillTimer(g_pad, kPadHover);
        KillTimer(g_pad, kPadHold);
        KillTimer(g_pad, kPadTop);
        KillTimer(g_pad, kPadTapFlush);
        KillTimer(g_pad, kPadDragLock);
        ShowWindow(g_pad, SW_HIDE);
    }
    if (g_vptr) ShowWindow(g_vptr, SW_HIDE);
    taskbar::changed();
}

void toggle_touchpad() {
    if (g_pad_shown) return hide_touchpad();
    g_pad_shown = true;
    g_pad_opened = GetTickCount64();
    g_pad_pos = {-1, -1};
    g_vcur = {GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
    draw_pad();
    ShowWindow(g_pad, SW_SHOWNOACTIVATE);
    SetTimer(g_pad, kPadSlide, ui::kSlideTick, nullptr);
    SetTimer(g_pad, kPadTop, 120, nullptr);
    update_vptr(false);
    taskbar::changed();
}

static LRESULT CALLBACK pad_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            if (wp == kPadSlide && g_pad_shown) draw_pad();
            if (wp == kPadHover && g_pad_shown) {
                KillTimer(w, kPadHover);
                forward_vcur_hover(true);
            }
            if (wp == kPadHold && g_pad_shown) {
                KillTimer(w, kPadHold);
                if (g_pad_mode == 2 && !g_pad_moved && !g_pad_drag_lock && !g_second_tap_pending) {
                    g_pad_hold_fired = true;
                    g_pad_mode = 0;
                    if (GetCapture() == w) ReleaseCapture();
                    send_click(true);  // press-and-hold on touchpad surface triggers right-click
                }
            }
            if (wp == kPadTapFlush && g_pad_shown) {
                KillTimer(w, kPadTapFlush);
                if (g_tap1_pending) {
                    g_tap1_pending = false;
                    send_click(false);
                }
            }
            if (wp == kPadDragLock && g_pad_shown) {
                KillTimer(w, kPadDragLock);
                if (g_pad_mode == 2 && g_second_tap_pending && !g_pad_drag_lock) {
                    g_second_tap_pending = false;
                    g_tap1_already_sent = false;
                    g_pad_drag_lock = true;
                    send_button(false, true);  // double-tap + hold latches drag even before moving
                }
            }
            if (wp == kPadTop && g_pad_shown) move_vptr();
            return 0;
        case WM_CAPTURECHANGED:
            KillTimer(w, kPadHold);
            KillTimer(w, kPadTapFlush);
            KillTimer(w, kPadDragLock);
            g_pad_mode = 0;
            g_btn_down_left = false;
            g_btn_down_right = false;
            g_pad_drag_lock = false;
            g_tap1_pending = false;
            g_second_tap_pending = false;
            g_tap1_already_sent = false;
            return 0;
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONDOWN: {
            RECT xr = pad_close(), ab = pad_android_btn(), hdr = pad_header(), surf = pad_surface(), sc = pad_scroll();
            RECT lb = pad_left_btn(), rb = pad_right_btn();
            if (PtInRect(&xr, p) || (status::has_android() && PtInRect(&ab, p))) return 0;
            if (PtInRect(&lb, p)) {
                KillTimer(w, kPadTapFlush);
                g_tap1_pending = false;
                g_last_tap_at = 0;
                g_btn_down_left = true;
                g_pad_hot = 2;
                send_button(false, true);
                draw_pad();
                return 0;
            }
            if (PtInRect(&rb, p)) {
                KillTimer(w, kPadTapFlush);
                g_tap1_pending = false;
                g_last_tap_at = 0;
                g_btn_down_right = true;
                g_pad_hot = 3;
                send_button(true, true);
                draw_pad();
                return 0;
            }
            g_pad_moved = false;
            g_pad_hold_fired = false;
            g_second_tap_pending = false;
            g_tap1_already_sent = false;
            g_pad_down_at = GetTickCount64();
            g_drag_origin = g_drag_last = Canvas::on_screen(w, p);
            if (PtInRect(&hdr, p)) {
                g_pad_mode = 1;
            } else if (PtInRect(&surf, p)) {
                g_pad_mode = 2;
                KillTimer(w, kPadDragLock);
                // Precision Touchpad double-tap: hold or slide on tap 2 -> drag (even slow), quick lift -> double-click.
                if (g_last_tap_at != 0 && g_pad_down_at - g_last_tap_at <= 450) {
                    KillTimer(w, kPadTapFlush);
                    g_tap1_already_sent = !g_tap1_pending;
                    g_tap1_pending = false;
                    g_last_tap_at = 0;
                    g_second_tap_pending = true;
                    SetTimer(w, kPadDragLock, 160, nullptr);
                } else {
                    if (g_tap1_pending) {
                        KillTimer(w, kPadTapFlush);
                        g_tap1_pending = false;
                        send_click(false);
                    }
                    g_last_tap_at = 0;
                    SetTimer(w, kPadHold, 450, nullptr);
                }
            } else if (PtInRect(&sc, p)) {
                g_pad_mode = 3;
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g_pad_mode != 0) {
                POINT sp = Canvas::on_screen(w, p);
                int dx = sp.x - g_drag_last.x, dy = sp.y - g_drag_last.y;
                const int thresh = g_pad_drag_lock ? px(1) : px(4);
                if (std::abs(sp.x - g_drag_origin.x) > thresh || std::abs(sp.y - g_drag_origin.y) > thresh) {
                    g_pad_moved = true;
                    KillTimer(w, kPadHold);
                    if (g_pad_mode == 2 && g_second_tap_pending && !g_pad_drag_lock) {
                        KillTimer(w, kPadDragLock);
                        g_second_tap_pending = false;
                        g_tap1_already_sent = false;
                        g_pad_drag_lock = true;
                        send_button(false, true);
                    }
                }
                g_drag_last = sp;
                if (g_pad_mode == 1) {
                    g_pad_pos.x += dx;
                    g_pad_pos.y += dy;
                    draw_pad();
                } else if (g_pad_mode == 2 && (dx || dy)) {
                    const int sw = std::max(1, GetSystemMetrics(SM_CXSCREEN)), sh = std::max(1, GetSystemMetrics(SM_CYSCREEN));
                    g_vcur.x = std::clamp<int>(g_vcur.x + dx * 2, 0, sw - 1);
                    g_vcur.y = std::clamp<int>(g_vcur.y + dy * 2, 0, sh - 1);
                    draw_pad();
                    sync_real_cursor(true);
                    if (!g_pad_drag_lock) SetTimer(w, kPadHover, 400, nullptr);
                } else if (g_pad_mode == 3 && dy) {
                    send_wheel(-dy * 4);
                }
                return 0;
            }
            RECT xr = pad_close(), lb = pad_left_btn(), rb = pad_right_btn(), ab = pad_android_btn();
            int hot = PtInRect(&xr, p) ? 1 : PtInRect(&lb, p) ? 2 : PtInRect(&rb, p) ? 3 : (status::has_android() && PtInRect(&ab, p)) ? 4 : 0;
            if (hot != g_pad_hot) {
                g_pad_hot = hot;
                draw_pad();
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_pad_hot) {
                g_pad_hot = 0;
                draw_pad();
            }
            return 0;
        case WM_LBUTTONUP: {
            KillTimer(w, kPadHold);
            KillTimer(w, kPadDragLock);
            if (g_btn_down_left) {
                g_btn_down_left = false;
                if (GetCapture() == w) ReleaseCapture();
                send_button(false, false);
                draw_pad();
                return 0;
            }
            if (g_btn_down_right) {
                g_btn_down_right = false;
                if (GetCapture() == w) ReleaseCapture();
                send_button(true, false);
                draw_pad();
                return 0;
            }
            const int mode = g_pad_mode;
            const bool moved = g_pad_moved;
            const bool held_right = g_pad_hold_fired;
            const bool drag_locked = g_pad_drag_lock;
            const bool second_pending = g_second_tap_pending;
            const bool tap1_sent = g_tap1_already_sent;
            g_pad_hold_fired = false;
            g_pad_drag_lock = false;
            g_second_tap_pending = false;
            g_tap1_already_sent = false;
            if (g_pad_mode) {
                g_pad_mode = 0;
                if (GetCapture() == w) ReleaseCapture();
            }
            RECT xr = pad_close(), ab = pad_android_btn();
            if (PtInRect(&xr, p)) return hide_touchpad(), 0;
            if (status::has_android() && PtInRect(&ab, p)) {
                ui::to_android(L"mouse", L"");
                return 0;
            }
            if (drag_locked) {
                send_button(false, false);  // release double-tap-and-hold drag cleanly
                return 0;
            }
            if (mode == 2 && held_right) return 0;
            if (mode == 2 && second_pending) {
                // Tap 2 lifted quickly without hold or move -> clean double-click!
                KillTimer(w, kPadHover);
                if (!tap1_sent) send_click(false);
                send_click(false);
                return 0;
            }
            if (mode == 2 && !moved) {
                KillTimer(w, kPadHover);
                const ULONGLONG now = GetTickCount64();
                if (now - g_pad_down_at <= 400) {
                    g_tap1_pending = true;
                    g_last_tap_at = now;
                    SetTimer(w, kPadTapFlush, 240, nullptr);
                } else {
                    g_last_tap_at = 0;
                }
                return 0;
            }
            if (mode == 2 && moved) {
                sync_real_cursor(true);
                SetTimer(w, kPadHover, 400, nullptr);
                return 0;
            }
            return 0;
        }
        case WM_RBUTTONDOWN:
            KillTimer(w, kPadHold);
            KillTimer(w, kPadTapFlush);
            KillTimer(w, kPadDragLock);
            g_tap1_pending = g_second_tap_pending = g_tap1_already_sent = false;
            g_last_tap_at = 0;
            return 0;
        case WM_RBUTTONUP: {
            KillTimer(w, kPadHold);
            RECT surf = pad_surface(), sc = pad_scroll();
            if (PtInRect(&surf, p) || PtInRect(&sc, p)) {
                KillTimer(w, kPadHover);
                send_click(true);  // 2-finger tap or Android press-and-hold right-clicks at g_vcur
            }
            return 0;
        }
        case WM_MOUSEWHEEL:
            KillTimer(w, kPadHold);
            KillTimer(w, kPadHover);
            KillTimer(w, kPadTapFlush);
            KillTimer(w, kPadDragLock);
            g_tap1_pending = g_second_tap_pending = g_tap1_already_sent = false;
            g_last_tap_at = 0;
            send_wheel(GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        case WM_MOUSEHWHEEL:
            KillTimer(w, kPadHold);
            KillTimer(w, kPadHover);
            KillTimer(w, kPadTapFlush);
            KillTimer(w, kPadDragLock);
            g_tap1_pending = g_second_tap_pending = g_tap1_already_sent = false;
            g_last_tap_at = 0;
            send_hwheel(GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        case WM_CLOSE: hide_touchpad(); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

void fit() {
    if (g_emoji_shown) draw_emoji();
    if (g_pad_shown) {
        draw_pad();
        update_vptr(false);
    }
}

void init() {
    g_emoji = ui::popup(L"PntEmoji", emoji_proc, WS_EX_NOACTIVATE);
    g_pad = ui::popup(L"PntTouchpad", pad_proc, WS_EX_NOACTIVATE);
    g_vptr = ui::popup(L"PntVPointer", DefWindowProcW, WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
}

}
