#include "snap.hpp"

#include "switcher.hpp"
#include "taskbar.hpp"
#include "texts.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using ui::px;

namespace snap {

namespace {

constexpr wchar_t kSnapVal[] = L"SnapLayouts";
constexpr UINT_PTR kPoll = 1, kSlide = 2, kPreviewAnim = 3, kGlide = 4, kAssistFade = 5;
constexpr ULONGLONG kPreviewAnimMs = 140, kAssistFadeMs = 140;

struct Zone {
    int group = -1;
    RECT tile{};               // in PntSnapBar client coordinates
    float fx0 = 0, fy0 = 0, fx1 = 1, fy1 = 1;  // normalized fraction inside work_area()
    bool maximize = false;
};

struct AssistItem {
    HWND window = nullptr;
    HICON icon = nullptr;
    std::wstring title;
    Canvas *picture = nullptr;
    RECT card{};
};

static HWND g_bar, g_preview, g_assist;
static bool g_enabled = true;  // controls the top Snap Layouts bar; edge/4-corner snap + Snap Assist always work
static bool g_bar_shown = false, g_preview_shown = false, g_assist_shown = false;
static bool g_lmb_was = false, g_dragging = false, g_cand_zoomed = false;
static HWND g_cand = nullptr, g_drag_win = nullptr;
static RECT g_cand_rect{}, g_bar_rect{};
static int g_hover = -1;       // index into g_zones when hovering PntSnapBar
static int g_edge_id = 0;      // 0: none, 1: L, 2: R, 3: TL, 4: BL, 5: TR, 6: BR, 7: Max
static Zone g_active_zone{};
static bool g_has_active_zone = false;
static ULONGLONG g_opened = 0, g_preview_started = 0;
static RECT g_preview_from{}, g_preview_to{};
static std::vector<Zone> g_zones;
static int g_bar_w = 0, g_bar_h = 0;

// Snap Glide / Snap Assist handoff state
static bool g_gliding = false;
static HWND g_glide_win = nullptr;

// Snap Assist state (offers remaining empty zone(s) after snapping)
static std::vector<Zone> g_assist_queue;
static std::vector<HWND> g_assist_used;
static std::vector<AssistItem> g_assist_items;
static Zone g_assist_zone{};
static RECT g_assist_rect{};
static int g_assist_hover = -1;
static ULONGLONG g_assist_opened = 0;

static void hide_assist();
static void open_assist_next();

static void load_enabled() {
    DWORD v = 1, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kSnapVal, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        g_enabled = v != 0;
    else
        g_enabled = true;  // default ON
}

static bool eligible_window(HWND w) {
    if (!w || !IsWindow(w) || !IsWindowVisible(w) || IsIconic(w)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return false;
    const LONG_PTR st = GetWindowLongPtrW(w, GWL_STYLE);
    if ((st & WS_CHILD) || (st & WS_CAPTION) != WS_CAPTION || !(st & WS_THICKFRAME)) return false;
    const LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (GetWindow(w, GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return false;
    return true;
}

static void build_layout() {
    g_zones.clear();
    const RECT work = ui::work_area();
    const int work_w = std::max(1, static_cast<int>(work.right - work.left));
    const bool five = work_w >= px(760);
    const int groups = five ? 5 : 4;
    const int pad_x = px(12), pad_y = px(10), grp_gap = px(12), z_gap = px(3);
    const int max_bar_w = std::max(px(280), work_w - px(32));
    const int gw = std::min<int>(px(86), std::max<int>(px(56), (max_bar_w - pad_x * 2 - (groups - 1) * grp_gap) / groups));
    const int gh = std::max<int>(px(38), MulDiv(gw, 54, 86));
    g_bar_w = pad_x * 2 + groups * gw + (groups - 1) * grp_gap;
    g_bar_h = pad_y * 2 + gh;

    auto add = [&](int g, int gx, float x0, float y0, float x1, float y1) {
        const int left = gx + static_cast<int>(std::lround(x0 * gw)) + (x0 > 0.01f ? z_gap / 2 : 0);
        const int right = gx + static_cast<int>(std::lround(x1 * gw)) - (x1 < 0.99f ? (z_gap - z_gap / 2) : 0);
        const int top = pad_y + static_cast<int>(std::lround(y0 * gh)) + (y0 > 0.01f ? z_gap / 2 : 0);
        const int bottom = pad_y + static_cast<int>(std::lround(y1 * gh)) - (y1 < 0.99f ? (z_gap - z_gap / 2) : 0);
        g_zones.push_back({g, {left, top, std::max(left + 2, right), std::max(top + 2, bottom)}, x0, y0, x1, y1, false});
    };

    int gx = pad_x, gi = 0;
    // 1. 50% / 50%
    add(gi, gx, 0.0f, 0.0f, 0.5f, 1.0f);
    add(gi, gx, 0.5f, 0.0f, 1.0f, 1.0f);
    gx += gw + grp_gap; ++gi;

    // 2. 67% / 33%
    add(gi, gx, 0.0f, 0.0f, 0.667f, 1.0f);
    add(gi, gx, 0.667f, 0.0f, 1.0f, 1.0f);
    gx += gw + grp_gap; ++gi;

    // 3. 3 Columns (wide screens)
    if (five) {
        add(gi, gx, 0.0f, 0.0f, 0.333f, 1.0f);
        add(gi, gx, 0.333f, 0.0f, 0.667f, 1.0f);
        add(gi, gx, 0.667f, 0.0f, 1.0f, 1.0f);
        gx += gw + grp_gap; ++gi;
    }

    // 4. 50% Left + 2 stacked quarters on Right
    add(gi, gx, 0.0f, 0.0f, 0.5f, 1.0f);
    add(gi, gx, 0.5f, 0.0f, 1.0f, 0.5f);
    add(gi, gx, 0.5f, 0.5f, 1.0f, 1.0f);
    gx += gw + grp_gap; ++gi;

    // 5. 2x2 Quarters
    add(gi, gx, 0.0f, 0.0f, 0.5f, 0.5f);
    add(gi, gx, 0.0f, 0.5f, 0.5f, 1.0f);
    add(gi, gx, 0.5f, 0.0f, 1.0f, 0.5f);
    add(gi, gx, 0.5f, 0.5f, 1.0f, 1.0f);

    const int bx = work.left + (work_w - g_bar_w) / 2;
    const int by = work.top + px(10);
    g_bar_rect = {bx, by, bx + g_bar_w, by + g_bar_h};
}

static RECT zone_screen_rect(const Zone &z) {
    const RECT work = ui::work_area();
    const int ww = std::max(1, static_cast<int>(work.right - work.left));
    const int wh = std::max(1, static_cast<int>(work.bottom - work.top));
    return {
        work.left + static_cast<int>(std::lround(z.fx0 * ww)),
        work.top + static_cast<int>(std::lround(z.fy0 * wh)),
        work.left + static_cast<int>(std::lround(z.fx1 * ww)),
        work.top + static_cast<int>(std::lround(z.fy1 * wh)),
    };
}

static RECT invisible_insets(HWND target) {
    RECT wr{}, cr{};
    if (!GetWindowRect(target, &wr) || !GetClientRect(target, &cr) || cr.right <= cr.left || cr.bottom <= cr.top)
        return {};
    POINT tl{cr.left, cr.top}, br{cr.right, cr.bottom};
    if (!ClientToScreen(target, &tl) || !ClientToScreen(target, &br)) return {};
    const LONG_PTR st = GetWindowLongPtrW(target, GWL_STYLE);
    if ((st & WS_CAPTION) != WS_CAPTION || !(st & WS_THICKFRAME)) return {};
    // Match win32k's visible_frame(): invisible sizing borders on left, right, and bottom
    // (leaving 1px of visible frame border beside the client area).
    const int max_in = std::max(0, GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER) - 1);
    RECT in{};
    in.left = std::clamp<int>(tl.x - wr.left - 1, 0, max_in);
    in.right = std::clamp<int>(wr.right - br.x - 1, 0, max_in);
    in.bottom = std::clamp<int>(wr.bottom - br.y - 1, 0, max_in);
    in.top = 0;
    return in;
}

static RECT compensated_target_rect(HWND target, const Zone &z, RECT *out_insets = nullptr) {
    RECT zr = zone_screen_rect(z);
    RECT in = invisible_insets(target);
    if (out_insets) *out_insets = in;
    zr.left -= in.left;
    zr.top -= in.top;
    zr.right += in.right;
    zr.bottom += in.bottom;
    return zr;
}

static void hide_preview() {
    if (g_bar) KillTimer(g_bar, kPreviewAnim);
    if (!g_preview_shown) return;
    g_preview_shown = false;
    if (g_preview) ShowWindow(g_preview, SW_HIDE);
}

static void render_preview_rect(const RECT &r, BYTE master_alpha) {
    if (!g_preview) return;
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= px(20) || h <= px(20)) return;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    uint32_t *bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void **>(&bits), nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bmp);
    if (bits) {
        // Authentic Windows 11 frosted glass snap preview sheet with crisp anti-aliased rounded border.
        const bool dark = GetRValue(ui::kText) > 128;
        const float rad = static_cast<float>(px(10));
        const float border_w = std::max(1.5f, px(15) / 10.0f);
        const float hx = w * 0.5f, hy = h * 0.5f;
        const float fr_base = dark ? 226.f : 252.f;
        const float fg_base = dark ? 235.f : 254.f;
        const float fb_base = dark ? 248.f : 255.f;
        const float fill_a_top = dark ? 74.f : 112.f;
        const float fill_a_bot = dark ? 48.f : 78.f;
        const float br_col = dark ? 255.f : 95.f;
        const float bg_col = dark ? 255.f : 102.f;
        const float bb_col = dark ? 255.f : 114.f;
        const float border_a = dark ? 175.f : 155.f;

        for (int y = 0; y < h; ++y) {
            const float vt = static_cast<float>(y) / std::max(1, h - 1);
            const float fa = fill_a_top + (fill_a_bot - fill_a_top) * vt;
            const uint32_t fa_i = static_cast<uint32_t>(fa + 0.5f);
            const uint32_t fill_px = (fa_i << 24)
                | (static_cast<uint32_t>(fr_base * fa / 255.f + 0.5f) << 16)
                | (static_cast<uint32_t>(fg_base * fa / 255.f + 0.5f) << 8)
                | static_cast<uint32_t>(fb_base * fa / 255.f + 0.5f);
            uint32_t *row = bits + size_t(y) * w;
            const bool edge_row = y < rad + 4 || y > h - rad - 5;
            const float dy = std::fabs(y + 0.5f - hy) - hy + rad;
            const float oy = dy > 0 ? dy : 0;
            for (int x = 0; x < w; ++x) {
                if (!edge_row && x >= static_cast<int>(border_w) + 2 && x < w - static_cast<int>(border_w) - 2) {
                    row[x] = fill_px;
                    continue;
                }
                const float dx = std::fabs(x + 0.5f - hx) - hx + rad;
                const float ox = dx > 0 ? dx : 0;
                const float d = std::sqrt(ox * ox + oy * oy) + (dx > dy ? (dx < 0 ? dx : 0) : (dy < 0 ? dy : 0)) - rad;
                const float cov = std::clamp(0.5f - d, 0.f, 1.f);
                if (cov <= 0.f) {
                    row[x] = 0;
                    continue;
                }
                const float inner = std::clamp(0.5f - (d + border_w), 0.f, 1.f);
                const float bt = 1.f - inner;
                const float a = (fa * inner + border_a * bt) * cov;
                const float cr = (fr_base * fa * inner + br_col * border_a * bt) / std::max(1.f, fa * inner + border_a * bt);
                const float cg = (fg_base * fa * inner + bg_col * border_a * bt) / std::max(1.f, fa * inner + border_a * bt);
                const float cb = (fb_base * fa * inner + bb_col * border_a * bt) / std::max(1.f, fa * inner + border_a * bt);
                const uint32_t ai = static_cast<uint32_t>(std::clamp(a, 0.f, 255.f) + 0.5f);
                row[x] = (ai << 24)
                    | (static_cast<uint32_t>(cr * a / 255.f + 0.5f) << 16)
                    | (static_cast<uint32_t>(cg * a / 255.f + 0.5f) << 8)
                    | static_cast<uint32_t>(cb * a / 255.f + 0.5f);
            }
        }
    }
    POINT dst{r.left, r.top}, src{0, 0};
    SIZE size{w, h};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, master_alpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(g_preview, nullptr, &dst, &size, dc, &src, 0, &bf, ULW_ALPHA);
    HWND after = (g_drag_win && IsWindow(g_drag_win)) ? g_drag_win : HWND_TOP;
    SetWindowPos(g_preview, after, r.left, r.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (g_bar && g_bar_shown) SetWindowPos(g_bar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    g_preview_shown = true;
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static void step_preview_anim() {
    if (!g_preview_shown && !g_has_active_zone) return;
    const float t = std::min<float>(1.0f, static_cast<float>(GetTickCount64() - g_preview_started) / kPreviewAnimMs);
    const float left = 1.0f - t;
    const float ease = 1.0f - left * left * left;
    auto lerp_i = [&](int a, int b) { return a + static_cast<int>(std::lround((b - a) * ease)); };
    RECT cur{
        lerp_i(g_preview_from.left, g_preview_to.left),
        lerp_i(g_preview_from.top, g_preview_to.top),
        lerp_i(g_preview_from.right, g_preview_to.right),
        lerp_i(g_preview_from.bottom, g_preview_to.bottom),
    };
    const BYTE alpha = static_cast<BYTE>(90 + static_cast<int>(165 * ease));
    render_preview_rect(cur, alpha);
    if (t >= 1.0f && g_bar) KillTimer(g_bar, kPreviewAnim);
}

static void show_preview(const Zone &z, POINT anchor_pt) {
    if (!g_preview) return;
    const RECT sr = zone_screen_rect(z);
    const int pad = px(2);
    g_preview_to = {sr.left + pad, sr.top + pad, sr.right - pad, sr.bottom - pad};
    const int tw = g_preview_to.right - g_preview_to.left;
    const int th = g_preview_to.bottom - g_preview_to.top;
    if (tw <= px(20) || th <= px(20)) return;

    const int cx = std::clamp<int>(anchor_pt.x, g_preview_to.left, g_preview_to.right);
    const int cy = std::clamp<int>(anchor_pt.y, g_preview_to.top, g_preview_to.bottom);
    auto pull = [](int target, int toward) { return target + (toward - target) / 5; };
    g_preview_from = {
        pull(g_preview_to.left, cx),
        pull(g_preview_to.top, cy),
        pull(g_preview_to.right, cx),
        pull(g_preview_to.bottom, cy),
    };
    g_preview_started = GetTickCount64();
    g_preview_shown = true;
    step_preview_anim();
    if (g_bar) SetTimer(g_bar, kPreviewAnim, ui::kSlideTick, nullptr);
}

static void draw_bar() {
    if (!g_bar_shown || !g_bar) return;
    if (g_zones.empty()) build_layout();
    Canvas c(g_bar_w, g_bar_h);
    c.fill({0, 0, g_bar_w, g_bar_h}, ui::kPanel);

    const HICON drag_ic = g_drag_win ? taskbar::icon_of(g_drag_win) : nullptr;
    for (int i = 0; i < static_cast<int>(g_zones.size()); ++i) {
        const RECT r = g_zones[i].tile;
        const bool hot = i == g_hover;
        c.round(r, px(4), hot ? ui::kAccent : ui::kBorder);
        RECT in{r.left + 1, r.top + 1, r.right - 1, r.bottom - 1};
        if (in.right > in.left && in.bottom > in.top)
            c.round(in, px(3), hot ? ui::kActive : ui::kHover);
        if (hot && drag_ic) {
            const int side = std::min<int>(px(16), std::min<int>(r.right - r.left - px(6), r.bottom - r.top - px(6)));
            if (side >= px(10)) c.icon(drag_ic, (r.left + r.right - side) / 2, (r.top + r.bottom - side) / 2, side);
        }
    }

    c.panel(px(10), ui::kBorder);
    if (GetTickCount64() - g_opened < ui::kSlideTime) {
        ui::slide_panel_to(c, g_bar, g_bar_rect.left, g_bar_rect.top, 1 /*Top: slide down*/, g_opened);
    } else {
        KillTimer(g_bar, kSlide);
        c.show(g_bar, g_bar_rect.left, g_bar_rect.top);
    }
    SetWindowPos(g_bar, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void show_bar() {
    if (g_bar_shown || !g_bar) return;
    build_layout();
    g_bar_shown = true;
    g_hover = -1;
    g_opened = GetTickCount64();
    draw_bar();
    SetTimer(g_bar, kSlide, ui::kSlideTick, nullptr);
}

static void hide_bar_only() {
    if (!g_bar_shown) return;
    g_bar_shown = false;
    g_hover = -1;
    if (g_bar) {
        KillTimer(g_bar, kSlide);
        ShowWindow(g_bar, SW_HIDE);
    }
}

// ---- Smooth Snap Glide Animation ---------------------------------------------------------------

static void stop_glide() {
    g_gliding = false;
    g_glide_win = nullptr;
    if (g_bar) KillTimer(g_bar, kGlide);
}

static void step_glide() {
    stop_glide();
    if (!g_assist_queue.empty()) open_assist_next();
}

static void adapt_assist_queue(const Zone &snapped, const RECT &actual_vis) {
    const RECT work = ui::work_area();
    const float ww = static_cast<float>(std::max<int>(1, work.right - work.left));
    const float wh = static_cast<float>(std::max<int>(1, work.bottom - work.top));
    const float vl = std::clamp((actual_vis.left - work.left) / ww, 0.0f, 1.0f);
    const float vt = std::clamp((actual_vis.top - work.top) / wh, 0.0f, 1.0f);
    const float vr = std::clamp((actual_vis.right - work.left) / ww, 0.0f, 1.0f);
    const float vb = std::clamp((actual_vis.bottom - work.top) / wh, 0.0f, 1.0f);

    for (Zone &az : g_assist_queue) {
        const bool v_ov = az.fy0 < snapped.fy1 - 0.02f && az.fy1 > snapped.fy0 + 0.02f;
        const bool h_ov = az.fx0 < snapped.fx1 - 0.02f && az.fx1 > snapped.fx0 + 0.02f;
        if (v_ov && std::fabs(az.fx0 - snapped.fx1) < 0.03f) az.fx0 = vr;
        if (v_ov && std::fabs(az.fx1 - snapped.fx0) < 0.03f) az.fx1 = vl;
        if (h_ov && std::fabs(az.fy0 - snapped.fy1) < 0.03f) az.fy0 = vb;
        if (h_ov && std::fabs(az.fy1 - snapped.fy0) < 0.03f) az.fy1 = vt;
    }
    std::erase_if(g_assist_queue, [&](const Zone &az) {
        return (az.fx1 - az.fx0) * ww < px(150) || (az.fy1 - az.fy0) * wh < px(110);
    });
}

static void start_glide(HWND target, const Zone &z) {
    if (!target || !IsWindow(target)) return;
    if (z.maximize) {
        g_assist_queue.clear();
        if (GetWindowLongPtrW(target, GWL_STYLE) & WS_MAXIMIZEBOX) ShowWindow(target, SW_MAXIMIZE);
        return;
    }
    if (IsIconic(target) || IsZoomed(target)) ShowWindow(target, SW_RESTORE);
    // Ask the compositor (win32k host.cpp) to perform a smooth 120 FPS DWM-style resize morph
    // with a single SetWindowPos so heavy apps like Explorer only re-layout once.
    SetPropW(target, L"PocketNT.SnapAnim", reinterpret_cast<HANDLE>(1));
    RECT in{};
    RECT to = compensated_target_rect(target, z, &in);
    SetWindowPos(target, nullptr, to.left, to.top, std::max<int>(px(120), to.right - to.left),
                 std::max<int>(px(80), to.bottom - to.top), SWP_NOZORDER | SWP_NOACTIVATE);

    // If the app enforces a larger minimum width/height (WM_GETMINMAXINFO), clamp its visible frame
    // cleanly inside work_area() so it never overflows off-screen, and adapt remaining Snap Assist zones.
    RECT actual{};
    if (GetWindowRect(target, &actual)) {
        const RECT work = ui::work_area();
        int nx = actual.left, ny = actual.top;
        const int vis_w = (actual.right - actual.left) - in.left - in.right;
        const int vis_h = (actual.bottom - actual.top) - in.top - in.bottom;
        if (nx + in.left + vis_w > work.right) nx = work.right - vis_w - in.left;
        if (nx + in.left < work.left) nx = work.left - in.left;
        if (ny + in.top + vis_h > work.bottom) ny = work.bottom - vis_h - in.top;
        if (ny + in.top < work.top) ny = work.top - in.top;
        if (nx != actual.left || ny != actual.top) {
            SetWindowPos(target, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            actual.right = nx + (actual.right - actual.left);
            actual.bottom = ny + (actual.bottom - actual.top);
            actual.left = nx;
            actual.top = ny;
        }
        RECT actual_vis{actual.left + in.left, actual.top + in.top, actual.right - in.right, actual.bottom - in.bottom};
        adapt_assist_queue(z, actual_vis);
    }

    if (!g_assist_queue.empty() && g_bar) {
        g_gliding = true;
        g_glide_win = target;
        SetTimer(g_bar, kGlide, 200, nullptr);  // open Snap Assist right as the compositor glide finishes
    }
}

// ---- Windows 11 Snap Assist (pick another open window for the empty zone) ----------------------

static void clear_assist_items() {
    for (AssistItem &it : g_assist_items) delete it.picture;
    g_assist_items.clear();
}

static void hide_assist() {
    g_assist_shown = false;
    g_assist_hover = -1;
    if (g_assist) {
        KillTimer(g_assist, kAssistFade);
        ShowWindow(g_assist, SW_HIDE);
    }
    clear_assist_items();
}

static void collect_assist_windows(int card_w, int card_h) {
    clear_assist_items();
    struct Ctx {
        std::vector<HWND> list;
    } ctx;
    EnumWindows([](HWND w, LPARAM lp) -> BOOL {
        auto *c = reinterpret_cast<Ctx *>(lp);
        if (!taskbar::on_taskbar(w) || switcher::away(w)) return TRUE;
        if (std::find(g_assist_used.begin(), g_assist_used.end(), w) != g_assist_used.end()) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == GetCurrentProcessId()) return TRUE;
        const LONG_PTR st = GetWindowLongPtrW(w, GWL_STYLE);
        if (!(st & WS_THICKFRAME)) return TRUE;
        c->list.push_back(w);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    if (ctx.list.size() > 8) ctx.list.resize(8);
    const ULONGLONG until = GetTickCount64() + 220;
    const int tw = std::max(px(40), card_w - px(16));
    const int th = std::max(px(30), card_h - px(34));
    for (HWND w : ctx.list) {
        wchar_t buf[128] = L"";
        GetWindowTextW(w, buf, 128);
        AssistItem it{};
        it.window = w;
        it.icon = taskbar::icon_of(w);
        it.title = buf[0] ? buf : L"Window";
        it.picture = switcher::capture(w, tw, th, until);
        g_assist_items.push_back(std::move(it));
    }
}

static void draw_assist() {
    if (!g_assist_shown || !g_assist || g_assist_items.empty()) return;
    const int w = g_assist_rect.right - g_assist_rect.left;
    const int h = g_assist_rect.bottom - g_assist_rect.top;
    if (w <= px(40) || h <= px(40)) return;

    const int n = static_cast<int>(g_assist_items.size());
    const int pad = px(12), gap = px(10);
    int cols = (w >= px(420) && n > 1) ? std::min(n, 3) : (w >= px(260) && n > 1 ? 2 : 1);
    int rows = (n + cols - 1) / cols;
    const int cw = std::max(px(80), (w - pad * 2 - (cols - 1) * gap) / cols);
    const int ch = std::min<int>(px(164), std::max<int>(px(76), (h - pad * 2 - (rows - 1) * gap) / rows));
    const int grid_w = cols * cw + (cols - 1) * gap;
    const int grid_h = rows * ch + (rows - 1) * gap;
    const int ox = (w - grid_w) / 2, oy = (h - grid_h) / 2;

    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);

    for (int i = 0; i < n; ++i) {
        AssistItem &it = g_assist_items[i];
        const int col = i % cols, row = i / cols;
        const RECT r{ox + col * (cw + gap), oy + row * (ch + gap), ox + col * (cw + gap) + cw, oy + row * (ch + gap) + ch};
        it.card = r;
        const bool hot = i == g_assist_hover;
        c.round(r, px(8), hot ? ui::kAccent : ui::kBorder);
        RECT in{r.left + 1, r.top + 1, r.right - 1, r.bottom - 1};
        c.round(in, px(7), hot ? ui::kActive : ui::kHover);

        c.icon(it.icon, r.left + px(8), r.top + px(6), px(14));
        c.text(it.title.c_str(), {r.left + px(26), r.top + px(4), r.right - px(8), r.top + px(24)}, ui::kText, ui::font(11, hot));

        const int top = r.top + px(26), room_w = cw - px(14), room_h = ch - px(32);
        if (room_w > px(12) && room_h > px(12)) {
            if (it.picture) {
                int pw = it.picture->width, ph = it.picture->height;
                if (pw > room_w) ph = std::max(1, MulDiv(ph, room_w, pw)), pw = room_w;
                if (ph > room_h) pw = std::max(1, MulDiv(pw, room_h, ph)), ph = room_h;
                const int px0 = r.left + (cw - pw) / 2;
                const int py0 = top + (room_h - ph) / 2;
                SetStretchBltMode(c.dc, HALFTONE);
                StretchBlt(c.dc, Canvas::from_right ? w - px0 - pw : px0, py0, pw, ph,
                           it.picture->dc, 0, 0, it.picture->width, it.picture->height, SRCCOPY);
            } else {
                const int side = std::min<int>(px(28), std::min(room_w, room_h));
                c.icon(it.icon, r.left + (cw - side) / 2, top + (room_h - side) / 2, side);
            }
        }
    }

    c.panel(px(10), ui::kBorder);
    const float t = std::min<float>(1.0f, static_cast<float>(GetTickCount64() - g_assist_opened) / kAssistFadeMs);
    const BYTE alpha = static_cast<BYTE>(80 + static_cast<int>(175 * t));
    c.show(g_assist, g_assist_rect.left, g_assist_rect.top, alpha);
    if (t >= 1.0f) KillTimer(g_assist, kAssistFade);
}

static void open_assist_next() {
    if (!g_assist || g_assist_queue.empty()) return;
    g_assist_zone = g_assist_queue.front();
    g_assist_queue.erase(g_assist_queue.begin());
    const RECT sr = zone_screen_rect(g_assist_zone);
    const int pad = px(10);
    g_assist_rect = {sr.left + pad, sr.top + pad, sr.right - pad, sr.bottom - pad};
    const int w = g_assist_rect.right - g_assist_rect.left;
    const int h = g_assist_rect.bottom - g_assist_rect.top;
    if (w < px(140) || h < px(100)) {
        g_assist_queue.clear();
        return;
    }
    collect_assist_windows(std::min<int>(px(200), w - px(24)), std::min<int>(px(150), h - px(24)));
    if (g_assist_items.empty()) {
        g_assist_queue.clear();
        return;
    }
    g_assist_shown = true;
    g_assist_hover = -1;
    g_assist_opened = GetTickCount64();
    draw_assist();
    ShowWindow(g_assist, SW_SHOW);
    SetForegroundWindow(g_assist);
    SetTimer(g_assist, kAssistFade, ui::kSlideTick, nullptr);
}

static LRESULT CALLBACK assist_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case WM_TIMER:
            if (wp == kAssistFade && g_assist_shown) draw_assist();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_assist_shown) {
                g_assist_queue.clear();
                hide_assist();
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                g_assist_queue.clear();
                hide_assist();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int hit = -1;
            for (int i = 0; i < static_cast<int>(g_assist_items.size()); ++i)
                if (PtInRect(&g_assist_items[i].card, p)) { hit = i; break; }
            if (hit != g_assist_hover) {
                g_assist_hover = hit;
                draw_assist();
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
                TrackMouseEvent(&t);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_assist_hover != -1) {
                g_assist_hover = -1;
                draw_assist();
            }
            return 0;
        case WM_LBUTTONUP: {
            for (int i = 0; i < static_cast<int>(g_assist_items.size()); ++i) {
                if (!PtInRect(&g_assist_items[i].card, p)) continue;
                HWND chosen = g_assist_items[i].window;
                Zone z = g_assist_zone;
                g_assist_used.push_back(chosen);
                hide_assist();
                if (IsWindow(chosen)) {
                    taskbar::bring(chosen);
                    start_glide(chosen, z);
                }
                return 0;
            }
            g_assist_queue.clear();
            hide_assist();
            return 0;
        }
        case WM_CLOSE:
            g_assist_queue.clear();
            hide_assist();
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static void build_assist_queue(int bar_zone_idx, int edge_id) {
    g_assist_queue.clear();
    if (bar_zone_idx >= 0 && bar_zone_idx < static_cast<int>(g_zones.size())) {
        const int grp = g_zones[bar_zone_idx].group;
        for (int i = 0; i < static_cast<int>(g_zones.size()); ++i)
            if (i != bar_zone_idx && g_zones[i].group == grp) g_assist_queue.push_back(g_zones[i]);
        return;
    }
    // Edge / 4-corner Snap Assist companion zones
    switch (edge_id) {
        case 1: g_assist_queue.push_back({-1, {}, 0.5f, 0.0f, 1.0f, 1.0f, false}); break;  // Left -> Right
        case 2: g_assist_queue.push_back({-1, {}, 0.0f, 0.0f, 0.5f, 1.0f, false}); break;  // Right -> Left
        case 3:  // Top-Left -> Bottom-Left, then Right half
            g_assist_queue.push_back({-1, {}, 0.0f, 0.5f, 0.5f, 1.0f, false});
            g_assist_queue.push_back({-1, {}, 0.5f, 0.0f, 1.0f, 1.0f, false});
            break;
        case 4:  // Bottom-Left -> Top-Left, then Right half
            g_assist_queue.push_back({-1, {}, 0.0f, 0.0f, 0.5f, 0.5f, false});
            g_assist_queue.push_back({-1, {}, 0.5f, 0.0f, 1.0f, 1.0f, false});
            break;
        case 5:  // Top-Right -> Bottom-Right, then Left half
            g_assist_queue.push_back({-1, {}, 0.5f, 0.5f, 1.0f, 1.0f, false});
            g_assist_queue.push_back({-1, {}, 0.0f, 0.0f, 0.5f, 1.0f, false});
            break;
        case 6:  // Bottom-Right -> Top-Right, then Left half
            g_assist_queue.push_back({-1, {}, 0.5f, 0.0f, 1.0f, 0.5f, false});
            g_assist_queue.push_back({-1, {}, 0.0f, 0.0f, 0.5f, 1.0f, false});
            break;
        default: break;
    }
}

static int detect_edge_zone(POINT pt, const RECT &work, Zone &out) {
    const int edge = px(18);
    const int corner = std::max<int>(px(72), (work.bottom - work.top) / 6);
    const bool at_l = pt.x <= work.left + edge;
    const bool at_r = pt.x >= work.right - edge;
    const bool at_t = pt.y <= work.top + edge;
    const bool near_t = pt.y <= work.top + corner;
    const bool near_b = pt.y >= work.bottom - corner;
    if (at_l && near_t) { out = {-1, {}, 0.0f, 0.0f, 0.5f, 0.5f, false}; return 3; }
    if (at_l && near_b) { out = {-1, {}, 0.0f, 0.5f, 0.5f, 1.0f, false}; return 4; }
    if (at_r && near_t) { out = {-1, {}, 0.5f, 0.0f, 1.0f, 0.5f, false}; return 5; }
    if (at_r && near_b) { out = {-1, {}, 0.5f, 0.5f, 1.0f, 1.0f, false}; return 6; }
    if (at_l) { out = {-1, {}, 0.0f, 0.0f, 0.5f, 1.0f, false}; return 1; }
    if (at_r) { out = {-1, {}, 0.5f, 0.0f, 1.0f, 1.0f, false}; return 2; }
    if (at_t && !g_enabled) { out = {-1, {}, 0.0f, 0.0f, 1.0f, 1.0f, true}; return 7; }
    return 0;
}

static void poll() {
    const bool lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (lmb && !g_lmb_was) {
        g_lmb_was = true;
        g_dragging = false;
        g_drag_win = nullptr;
        g_edge_id = 0;
        g_has_active_zone = false;
        HWND fw = GetForegroundWindow();
        if (eligible_window(fw) && GetWindowRect(fw, &g_cand_rect)) {
            g_cand = fw;
            g_cand_zoomed = IsZoomed(fw) != 0;
        } else {
            g_cand = nullptr;
            g_cand_zoomed = false;
        }
        return;
    }
    if (lmb && g_lmb_was) {
        if (!g_dragging && g_cand) {
            RECT cur{};
            if (!IsWindow(g_cand) || !GetWindowRect(g_cand, &cur)) {
                g_cand = nullptr;
                return;
            }
            const int cw = cur.right - cur.left, ch = cur.bottom - cur.top;
            const int ow = g_cand_rect.right - g_cand_rect.left, oh = g_cand_rect.bottom - g_cand_rect.top;
            const bool unmaxed = g_cand_zoomed && !IsZoomed(g_cand);
            if (unmaxed || (cw == ow && ch == oh &&
                (std::abs(cur.left - g_cand_rect.left) >= px(4) || std::abs(cur.top - g_cand_rect.top) >= px(4)))) {
                g_dragging = true;
                g_drag_win = g_cand;
                stop_glide();
                g_assist_queue.clear();
                hide_assist();
            }
        }
        if (g_dragging) {
            POINT pt{};
            GetCursorPos(&pt);
            const RECT work = ui::work_area();

            // 1. Optional top-edge Snap Layouts bar (when enabled in Taskbar Settings).
            if (g_enabled) {
                const bool near_corners = pt.x <= work.left + px(24) || pt.x >= work.right - px(24);
                if (!g_bar_shown && !near_corners && pt.y <= work.top + px(22)) {
                    g_edge_id = 0;
                    show_bar();
                } else if (g_bar_shown && pt.y > g_bar_rect.bottom + px(48)) {
                    hide_bar_only();
                    if (g_edge_id == 0) {
                        g_has_active_zone = false;
                        hide_preview();
                    }
                }
            } else if (g_bar_shown) {
                hide_bar_only();
            }

            if (g_bar_shown) {
                int hit = -1;
                if (PtInRect(&g_bar_rect, pt)) {
                    POINT lp{pt.x - g_bar_rect.left, pt.y - g_bar_rect.top};
                    if (Canvas::from_right) lp.x = g_bar_w - 1 - lp.x;
                    for (int i = 0; i < static_cast<int>(g_zones.size()); ++i) {
                        if (PtInRect(&g_zones[i].tile, lp)) { hit = i; break; }
                    }
                }
                if (hit != g_hover) {
                    g_hover = hit;
                    if (hit >= 0) {
                        g_edge_id = 0;
                        g_active_zone = g_zones[hit];
                        g_has_active_zone = true;
                        show_preview(g_active_zone, pt);
                    } else {
                        g_has_active_zone = false;
                        hide_preview();
                    }
                    draw_bar();
                }
                if (g_hover >= 0) return;
            }

            // 2. Always-available Windows 11 Aero Snap on left/right edges, 4 corners, and top (when bar is off).
            Zone ez{};
            const int eid = detect_edge_zone(pt, work, ez);
            if (eid != g_edge_id) {
                g_edge_id = eid;
                if (eid > 0) {
                    g_active_zone = ez;
                    g_has_active_zone = true;
                    show_preview(ez, pt);
                } else {
                    g_has_active_zone = false;
                    hide_preview();
                }
            }
        }
        return;
    }
    if (!lmb && g_lmb_was) {
        g_lmb_was = false;
        const bool do_snap = g_dragging && g_has_active_zone;
        HWND target = g_drag_win;
        Zone chosen = g_active_zone;
        const int bar_idx = g_bar_shown ? g_hover : -1;
        const int eid = g_edge_id;
        g_dragging = false;
        g_drag_win = nullptr;
        g_cand = nullptr;
        g_edge_id = 0;
        g_has_active_zone = false;
        hide_preview();
        hide_bar_only();
        if (do_snap && target && IsWindow(target)) {
            g_assist_used.clear();
            g_assist_used.push_back(target);
            build_assist_queue(bar_idx, eid);
            start_glide(target, chosen);
        }
    }
}

static LRESULT CALLBACK bar_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            if (wp == kPoll) poll();
            if (wp == kSlide && g_bar_shown) draw_bar();
            if (wp == kPreviewAnim) step_preview_anim();
            if (wp == kGlide) step_glide();
            return 0;
        case WM_CLOSE: hide(); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

}  // namespace

bool enabled() { return g_enabled; }

void set_enabled(bool on) {
    g_enabled = on;
    const DWORD v = on ? 1u : 0u;
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kSnapVal, REG_DWORD, &v, sizeof v);
    if (!on) hide_bar_only();
}

bool shown() { return g_bar_shown || g_assist_shown; }

void hide() {
    stop_glide();
    hide_preview();
    hide_bar_only();
    g_assist_queue.clear();
    hide_assist();
}

void fit() {
    if (g_bar_shown) {
        build_layout();
        draw_bar();
    }
    if (g_preview_shown && g_has_active_zone) {
        const RECT sr = zone_screen_rect(g_active_zone);
        const int pad = px(2);
        g_preview_to = {sr.left + pad, sr.top + pad, sr.right - pad, sr.bottom - pad};
        render_preview_rect(g_preview_to, 255);
    }
    if (g_assist_shown) draw_assist();
}

void init() {
    load_enabled();
    g_bar = ui::popup(L"PntSnapBar", bar_proc, WS_EX_NOACTIVATE);
    g_assist = ui::popup(L"PntSnapAssist", assist_proc);
    // Non-topmost layered transparent sheet so the frosted glass preview sits directly behind the dragged window.
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof cls;
    cls.lpfnWndProc = DefWindowProcW;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"PntSnapPreview";
    RegisterClassExW(&cls);
    g_preview = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                cls.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, cls.hInstance, nullptr);
    if (g_preview) ui::set_acrylic(g_preview, ui::transparency_enabled());
    if (g_bar) SetTimer(g_bar, kPoll, 25, nullptr);
}

}  // namespace snap
