#include "search.hpp"

#include "programs.hpp"
#include "start.hpp"
#include "taskbar.hpp"
#include "texts.hpp"

#include <objbase.h>

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cwctype>
#include <memory>
#include <string>
#include <vector>

using programs::Program;
using ui::px;

namespace search {

static constexpr UINT kFound = WM_APP + 20;
static constexpr UINT kFilesFound = WM_APP + 21;
static constexpr UINT_PTR kSlide = 1, kTipTimer = 2;
static int g_tip_key = 0;
static constexpr wchar_t kRecentVal[] = L"SearchRecent";

enum class Tab { All = 0, Apps = 1, Documents = 2, Settings = 3, Folders = 4, Photos = 5, Count = 6 };

struct SettingEntry {
    const wchar_t *name;
    const wchar_t *keywords;
    const wchar_t *file;
    const wchar_t *args;
    wchar_t glyph;
    bool open_taskbar_settings;
    bool quick_chip;
};

static const SettingEntry kSettings[] = {
    {L"Sound settings", L"sound audio volume speaker microphone mmsys", L"control.exe", L"mmsys.cpl", 0xE767, false, true},
    {L"Network settings", L"network wifi ethernet lan adapter internet ncpa", L"control.exe", L"ncpa.cpl", 0xE701, false, true},
    {L"Power options", L"power battery sleep plan edit power plan powercfg", L"control.exe", L"powercfg.cpl", 0xE83F, false, true},
    {L"Date & time", L"date time clock timezone timedate", L"control.exe", L"timedate.cpl", 0xE823, false, true},
    {L"Display & fonts", L"display screen fonts appearance screen saver", L"explorer.exe", L"shell:Fonts", 0xE7F4, false, true},
    {L"Mouse settings", L"mouse pointer touchpad cursor main", L"control.exe", L"main.cpl", 0xE962, false, true},
    {L"Taskbar settings", L"taskbar settings align autohide combine position small search peek", nullptr, nullptr, 0xE713, true, true},
    {L"System properties", L"system about environment variables sysdm", L"control.exe", L"sysdm.cpl", 0xE770, false, true},
    {L"Apps & features", L"uninstall apps programs features appwiz", L"control.exe", L"appwiz.cpl", 0xE74C, false, false},
    {L"Task Manager", L"taskmgr cpu memory gpu processes performance", L"taskmgr.exe", nullptr, 0xE9D9, false, false},
    {L"Control Panel", L"control settings system panel", L"control.exe", nullptr, 0xE713, false, false},
    {L"File Explorer", L"explorer files folders drive storage", L"explorer.exe", L"C:\\", 0xE8B7, false, false},
    {L"Command Prompt", L"cmd terminal console shell", L"cmd.exe", nullptr, 0xE756, false, false},
    {L"PowerShell", L"powershell ps terminal console", L"powershell.exe", nullptr, 0xE756, false, false},
    {L"Registry Editor", L"regedit registry", L"regedit.exe", nullptr, 0xE74C, false, false},
    {L"Device Manager", L"devices hardware drivers devmgmt", L"devmgmt.msc", nullptr, 0xE964, false, false},
    {L"Region settings", L"region language format locale intl", L"control.exe", L"intl.cpl", 0xE774, false, false},
    {L"Accessibility", L"accessibility ease of access narrator magnifier", L"control.exe", L"/name Microsoft.EaseOfAccessCenter", 0xE776, false, false},
};

struct LocalFile {
    enum class Type { Document, Folder, Photo } type;
    std::wstring name;
    std::wstring path;
    std::wstring parent;
    HICON icon = nullptr;
};

struct RecentEntry {
    wchar_t kind = 0;  // 'A' = app path, 'S' = setting name, 'F' = file/folder path
    std::wstring id;
};

struct Result {
    enum class Kind { App, Setting, Document, Folder, Photo, RunCommand } kind;
    int index = -1;
    std::wstring title;
    std::wstring subtitle;
    std::wstring path;
    HICON icon = nullptr;
    wchar_t glyph = 0;
    RECT rect{};
    bool best_match = false;
    bool from_recent = false;
};

struct SectionHeader {
    RECT rect{};
    std::wstring label;
    int count = 0;
    Tab target = Tab::All;
    bool clickable = false;
};

struct QuickChip {
    RECT rect{};
    int setting_idx = -1;
    std::wstring label;
};

struct PreviewAction {
    enum class Id { Open, NoAdmin, OpenLocation, ToggleStartPin, ToggleBarPin, Uninstall, CopyPath, Properties } id;
    RECT rect{};
    wchar_t glyph = 0;
    std::wstring label;
};

static HWND g_window;
static bool g_shown, g_looking, g_looking_files, g_caret;
static ULONGLONG g_opened;
static Tab g_tab = Tab::All;

static std::vector<Program> g_apps;
static std::vector<LocalFile> g_files;
static std::vector<std::wstring> g_start_pins;
static std::vector<RecentEntry> g_recent;
static std::wstring g_query;
static std::wstring g_autocomplete;

static std::vector<Result> g_results;          // Left scrollable items (Recent in Home, Results in Search)
static std::vector<SectionHeader> g_headers;   // Section headers inside left scrollable area
static std::vector<QuickChip> g_chips;         // Home right: Quick searches pills
static std::vector<Result> g_top_apps;         // Home right: Top apps 3x2 cards
static std::vector<PreviewAction> g_actions;   // Results right: Preview card action rows
static RECT g_quick_card{};
static RECT g_preview_card{};
static RECT g_tab_rects[static_cast<int>(Tab::Count)]{};

static int g_selected = 0;
static int g_hover_left = -1;
static int g_hover_hdr = -1;
static int g_hover_tab = -1;
static int g_hover_chip = -1;
static int g_hover_top = -1;
static int g_hover_action = -1;
static bool g_hover_back = false, g_hover_more = false, g_hover_clear = false, g_hover_sb = false;

static int g_scroll = 0, g_content_h = 0;
static SIZE g_size{};
static bool g_dragging = false, g_sb_drag = false, g_in_menu = false;
static int g_drag_y = 0, g_drag_scroll = 0, g_sb_grab_y = 0;
static std::unique_ptr<Canvas> g_frame;

// Fluent rounded context menu with Segoe Fluent Icons (matches Start menu).
struct FluentEntry {
    UINT id = 0;
    wchar_t glyph = 0;
    std::wstring label;
    bool sep = false;
};

static HWND g_fmenu;
static bool g_fmenu_open = false;
static std::vector<FluentEntry> g_fmenu_items;
static std::vector<RECT> g_fmenu_rects;
static int g_fmenu_hover = -1, g_fmenu_w = 0, g_fmenu_h = 0, g_fmenu_x = 0, g_fmenu_y = 0;
static UINT g_fmenu_result = 0;

static void draw_fmenu() {
    if (!g_fmenu_open || !g_fmenu || g_fmenu_w <= 0 || g_fmenu_h <= 0) return;
    Canvas c(g_fmenu_w, g_fmenu_h);
    c.fill({0, 0, g_fmenu_w, g_fmenu_h}, ui::kPanel);
    for (size_t i = 0; i < g_fmenu_items.size(); ++i) {
        const FluentEntry &e = g_fmenu_items[i];
        const RECT &r = g_fmenu_rects[i];
        if (e.sep) {
            const int mid = (r.top + r.bottom) / 2;
            c.fill({r.left + px(8), mid, r.right - px(8), mid + 1}, ui::kBorder);
            continue;
        }
        if (static_cast<int>(i) == g_fmenu_hover) c.round(r, px(6), ui::kHover);
        if (e.glyph) c.symbol(e.glyph, {r.left + px(6), r.top, r.left + px(34), r.bottom}, ui::kText, 13);
        c.text(e.label.c_str(), {r.left + px(38), r.top, r.right - px(12), r.bottom}, ui::kText, ui::font(12));
    }
    c.panel(px(8), ui::kBorder);
    c.show(g_fmenu, g_fmenu_x, g_fmenu_y);
}

static void close_fmenu() {
    if (!g_fmenu_open) return;
    g_fmenu_open = false;
    g_fmenu_hover = -1;
    ShowWindow(g_fmenu, SW_HIDE);
    Canvas(1, 1).show(g_fmenu, 0, 0);
}

static LRESULT CALLBACK fmenu_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_fmenu_open) close_fmenu();
            return 0;
        case WM_CANCELMODE:
        case WM_CLOSE:
            close_fmenu();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                close_fmenu();
            } else if ((wp == VK_DOWN || wp == VK_UP) && !g_fmenu_items.empty()) {
                int step = (wp == VK_DOWN) ? 1 : -1;
                int cur = g_fmenu_hover;
                for (size_t k = 0; k < g_fmenu_items.size(); ++k) {
                    cur = (cur + step + static_cast<int>(g_fmenu_items.size())) % static_cast<int>(g_fmenu_items.size());
                    if (!g_fmenu_items[cur].sep) { g_fmenu_hover = cur; draw_fmenu(); break; }
                }
            } else if (wp == VK_RETURN && g_fmenu_hover >= 0 && g_fmenu_hover < static_cast<int>(g_fmenu_items.size())) {
                g_fmenu_result = g_fmenu_items[g_fmenu_hover].id;
                close_fmenu();
            }
            return 0;
        case WM_MOUSEMOVE: {
            int hov = -1;
            for (size_t i = 0; i < g_fmenu_rects.size(); ++i)
                if (!g_fmenu_items[i].sep && PtInRect(&g_fmenu_rects[i], p)) { hov = static_cast<int>(i); break; }
            if (hov != g_fmenu_hover) { g_fmenu_hover = hov; draw_fmenu(); }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_fmenu_hover != -1) { g_fmenu_hover = -1; draw_fmenu(); }
            return 0;
        case WM_LBUTTONUP:
            for (size_t i = 0; i < g_fmenu_rects.size(); ++i) {
                if (!g_fmenu_items[i].sep && PtInRect(&g_fmenu_rects[i], p)) {
                    g_fmenu_result = g_fmenu_items[i].id;
                    close_fmenu();
                    return 0;
                }
            }
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static UINT show_fluent_menu(std::vector<FluentEntry> items, POINT at, bool align_right = false) {
    if (!g_fmenu || items.empty() || g_fmenu_open) return 0;
    taskbar::hide_tip();
    Canvas measure(1, 1);
    SelectObject(measure.dc, ui::font(12));
    int max_tw = px(130);
    for (const FluentEntry &e : items) {
        if (e.sep) continue;
        SIZE sz{};
        GetTextExtentPoint32W(measure.dc, e.label.c_str(), static_cast<int>(e.label.size()), &sz);
        max_tw = std::max<int>(max_tw, sz.cx);
    }
    const int pad = px(5);
    g_fmenu_w = std::min<int>(px(300), max_tw + px(56));
    g_fmenu_rects.clear();
    int y = pad;
    for (const FluentEntry &e : items) {
        int h = e.sep ? px(9) : px(34);
        g_fmenu_rects.push_back({pad, y, g_fmenu_w - pad, y + h});
        y += h + (e.sep ? 0 : px(2));
    }
    g_fmenu_h = y + pad;
    const RECT work = ui::work_area();
    int x = align_right ? (at.x - g_fmenu_w) : at.x;
    int py = at.y;
    if (x + g_fmenu_w > work.right - px(4)) x = work.right - g_fmenu_w - px(4);
    if (x < work.left + px(4)) x = work.left + px(4);
    if (py + g_fmenu_h > work.bottom - px(4)) py = std::max<int>(work.top + px(4), at.y - g_fmenu_h);
    if (py < work.top + px(4)) py = work.top + px(4);
    g_fmenu_x = x;
    g_fmenu_y = py;
    g_fmenu_items = std::move(items);
    g_fmenu_hover = -1;
    g_fmenu_result = 0;
    g_fmenu_open = true;

    const bool prev_in = g_in_menu;
    g_in_menu = true;
    draw_fmenu();
    ShowWindow(g_fmenu, SW_SHOW);
    SetForegroundWindow(g_fmenu);
    SetFocus(g_fmenu);
    MSG msg{};
    while (g_fmenu_open && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    close_fmenu();
    g_in_menu = prev_in;
    if (g_shown && !g_in_menu) {
        SetForegroundWindow(g_window);
        SetFocus(g_window);
    }
    UINT res = g_fmenu_result;
    g_fmenu_items.clear();
    g_fmenu_rects.clear();
    return res;
}

static bool two_pane() { return g_size.cx >= px(520); }
static RECT input_rect() { return {px(20), px(16), g_size.cx - px(20), px(52)}; }
static RECT clear_rect() {
    RECT r = input_rect();
    return {r.right - px(34), r.top + px(4), r.right - px(6), r.bottom - px(4)};
}
static RECT back_rect() { return {px(20), px(62), px(50), px(90)}; }
static RECT more_rect() { return {g_size.cx - px(52), px(62), g_size.cx - px(20), px(90)}; }
static RECT left_pane() {
    const int top = g_query.empty() ? px(94) : px(102);
    const int right = two_pane() ? (g_query.empty() ? g_size.cx * 40 / 100 : g_size.cx * 46 / 100) : g_size.cx - px(16);
    return {px(16), top, right, g_size.cy - px(14)};
}
static RECT sb_track() {
    const RECT lp = left_pane();
    return {lp.right - px(12), lp.top, lp.right + px(2), lp.bottom};
}
static RECT sb_thumb() {
    const RECT lp = left_pane();
    const int vh = lp.bottom - lp.top;
    if (g_content_h <= vh || vh <= 0) return {};
    const int max_scroll = std::max(1, g_content_h - vh);
    const int len = std::max(px(28), vh * vh / g_content_h);
    const int at = lp.top + (vh - len) * g_scroll / max_scroll;
    return {lp.right - px(10), at, lp.right, at + len};
}
static void scroll_from_thumb(int thumb_top) {
    const RECT lp = left_pane();
    const int vh = lp.bottom - lp.top;
    if (g_content_h <= vh || vh <= 0) return;
    const int len = std::max(px(28), vh * vh / g_content_h);
    const int span = std::max(1, vh - len);
    const int clamped = std::clamp<int>(thumb_top - lp.top, 0, span);
    g_scroll = clamped * (g_content_h - vh) / span;
}
static RECT right_pane() {
    const int top = g_query.empty() ? px(64) : px(102);
    const int left = (g_query.empty() ? g_size.cx * 40 / 100 : g_size.cx * 46 / 100) + px(10);
    return {left, top, g_size.cx - px(20), g_size.cy - px(16)};
}

static bool same_ci(const std::wstring &a, const std::wstring &b) { return lstrcmpiW(a.c_str(), b.c_str()) == 0; }

static std::wstring strip_mnemonic(const wchar_t *s) {
    std::wstring out;
    if (!s) return out;
    for (size_t i = 0; s[i]; ++i) {
        if (s[i] == L'&') {
            if (s[i + 1] == L'&') {
                out.push_back(L'&');
                ++i;
            }
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

static std::wstring reg_str(HKEY key, const wchar_t *val) {
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(key, val, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS || bytes < 2) return {};
    if (type != REG_SZ && type != REG_EXPAND_SZ) return {};
    std::wstring buf(bytes / sizeof(wchar_t) + 1, L'\0');
    if (RegQueryValueExW(key, val, nullptr, &type, reinterpret_cast<BYTE *>(buf.data()), &bytes) != ERROR_SUCCESS) return {};
    buf.resize(lstrlenW(buf.c_str()));
    if (type == REG_EXPAND_SZ && buf.find(L'%') != std::wstring::npos) {
        wchar_t exp[MAX_PATH * 2] = L"";
        if (ExpandEnvironmentStringsW(buf.c_str(), exp, ARRAYSIZE(exp))) return exp;
    }
    return buf;
}

static DWORD reg_dword(HKEY key, const wchar_t *val, DWORD def = 0) {
    DWORD out = def, sz = sizeof out, type = 0;
    if (RegQueryValueExW(key, val, nullptr, &type, reinterpret_cast<BYTE *>(&out), &sz) == ERROR_SUCCESS && type == REG_DWORD)
        return out;
    return def;
}

static std::wstring normalize_path_prefix(std::wstring p) {
    while (!p.empty() && (p.front() == L'"' || iswspace(p.front()))) p.erase(p.begin());
    size_t comma = p.rfind(L',');
    if (comma != std::wstring::npos) {
        bool digits = true;
        for (size_t i = comma + 1; i < p.size(); ++i)
            if (p[i] != L'-' && !iswdigit(p[i])) { digits = false; break; }
        if (digits) p.resize(comma);
    }
    while (!p.empty() && (p.back() == L'"' || iswspace(p.back()))) p.pop_back();
    return p;
}

// Finds an UninstallString in Windows' Uninstall registry keys (same source as Control Panel -> Programs and Features).
static std::wstring find_uninstall_command(const Program &p) {
    if (!p.place.empty()) return {};
    const std::wstring target = normalize_path_prefix(!p.target.empty() ? p.target : p.path);
    wchar_t sysdir[MAX_PATH] = L"";
    GetSystemDirectoryW(sysdir, MAX_PATH);
    if (!target.empty() && sysdir[0] && lstrlenW(target.c_str()) >= lstrlenW(sysdir) &&
        StrCmpNIW(target.c_str(), sysdir, lstrlenW(sysdir)) == 0) {
        return {};  // Built-in System32 tools are not Control Panel uninstallable apps.
    }

    struct Root { HKEY hive; const wchar_t *sub; };
    static const Root kRoots[] = {
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"},
        {HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"},
    };
    const std::wstring target_dir = [&]() -> std::wstring {
        size_t sl = target.find_last_of(L"\\/");
        return sl != std::wstring::npos ? target.substr(0, sl) : L"";
    }();

    for (const Root &rt : kRoots) {
        HKEY base = nullptr;
        if (RegOpenKeyExW(rt.hive, rt.sub, 0, KEY_READ, &base) != ERROR_SUCCESS) continue;
        wchar_t subname[256];
        for (DWORD idx = 0;; ++idx) {
            DWORD len = ARRAYSIZE(subname);
            if (RegEnumKeyExW(base, idx, subname, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            HKEY sk = nullptr;
            if (RegOpenKeyExW(base, subname, 0, KEY_READ, &sk) != ERROR_SUCCESS) continue;
            if (reg_dword(sk, L"SystemComponent", 0) != 0 || !reg_str(sk, L"ParentKeyName").empty()) {
                RegCloseKey(sk);
                continue;
            }
            std::wstring uninst = reg_str(sk, L"UninstallString");
            if (uninst.empty()) {
                RegCloseKey(sk);
                continue;
            }
            std::wstring dname = reg_str(sk, L"DisplayName");
            std::wstring dicon = normalize_path_prefix(reg_str(sk, L"DisplayIcon"));
            std::wstring iloc = normalize_path_prefix(reg_str(sk, L"InstallLocation"));
            while (!iloc.empty() && (iloc.back() == L'\\' || iloc.back() == L'/')) iloc.pop_back();
            RegCloseKey(sk);

            bool matched = false;
            if (!dname.empty() && same_ci(dname, p.name)) matched = true;
            else if (!target.empty() && !dicon.empty() && same_ci(dicon, target)) matched = true;
            else if (!target_dir.empty() && !iloc.empty() && iloc.size() >= 6 &&
                     target_dir.size() >= iloc.size() &&
                     StrCmpNIW(target_dir.c_str(), iloc.c_str(), static_cast<int>(iloc.size())) == 0 &&
                     (target_dir.size() == iloc.size() || target_dir[iloc.size()] == L'\\')) {
                matched = true;
            }
            if (matched) {
                RegCloseKey(base);
                return uninst;
            }
        }
        RegCloseKey(base);
    }
    return {};
}

static void run_uninstall_command(const std::wstring &cmd) {
    if (cmd.empty()) return;
    std::wstring line = cmd;
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return;
    }
    ui::open(L"control.exe", L"appwiz.cpl");
}

static COLORREF accent_fg() {
    const int lum = GetRValue(ui::kAccent) * 299 + GetGValue(ui::kAccent) * 587 + GetBValue(ui::kAccent) * 114;
    return lum > 140000 ? RGB(16, 16, 16) : RGB(255, 255, 255);
}

static int app_index_of(const std::wstring &path) {
    for (int by = 0; by < 3; ++by)
        for (size_t i = 0; i < g_apps.size(); ++i)
            if (programs::is(g_apps[i], path, by)) return static_cast<int>(i);
    return -1;
}

static int file_index_of(const std::wstring &path) {
    for (size_t i = 0; i < g_files.size(); ++i)
        if (same_ci(g_files[i].path, path)) return static_cast<int>(i);
    return -1;
}

static int setting_index_of(const std::wstring &name) {
    for (int i = 0; i < static_cast<int>(ARRAYSIZE(kSettings)); ++i) {
        const wchar_t *nm = kSettings[i].open_taskbar_settings ? text_of(Text::TaskbarSettings) : kSettings[i].name;
        if (same_ci(nm, name) || same_ci(kSettings[i].name, name)) return i;
    }
    return -1;
}

static void load_recent() {
    g_recent.clear();
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kRecentVal, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < 4)
        return;
    std::vector<wchar_t> data(size / 2 + 2);
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kRecentVal, RRF_RT_REG_MULTI_SZ, nullptr, data.data(), &size) != ERROR_SUCCESS)
        return;
    for (const wchar_t *p = data.data(); *p; p += lstrlenW(p) + 1) {
        if ((p[0] == L'A' || p[0] == L'S' || p[0] == L'F') && p[1] == L'\t' && p[2]) {
            g_recent.push_back({p[0], p + 2});
        }
    }
}

static void save_recent() {
    std::wstring all;
    const size_t limit = std::min<size_t>(g_recent.size(), 16);
    for (size_t i = 0; i < limit; ++i) {
        all.push_back(g_recent[i].kind);
        all.push_back(L'\t');
        all += g_recent[i].id;
        all.push_back(L'\0');
    }
    all.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kRecentVal, REG_MULTI_SZ, all.data(), static_cast<DWORD>(all.size() * sizeof(wchar_t)));
}

static void push_recent(wchar_t kind, const std::wstring &id) {
    if (id.empty()) return;
    std::erase_if(g_recent, [&](const RecentEntry &e) { return e.kind == kind && same_ci(e.id, id); });
    g_recent.insert(g_recent.begin(), {kind, id});
    if (g_recent.size() > 16) g_recent.resize(16);
    save_recent();
}

static void remove_recent(const Result &res) {
    if (res.kind == Result::Kind::App && res.index >= 0 && res.index < static_cast<int>(g_apps.size())) {
        std::erase_if(g_recent, [&](const RecentEntry &e) { return e.kind == L'A' && same_ci(e.id, g_apps[res.index].path); });
    } else if (res.kind == Result::Kind::Setting && res.index >= 0 && res.index < static_cast<int>(ARRAYSIZE(kSettings))) {
        std::erase_if(g_recent, [&](const RecentEntry &e) { return e.kind == L'S' && same_ci(e.id, kSettings[res.index].name); });
    } else if (!res.path.empty()) {
        std::erase_if(g_recent, [&](const RecentEntry &e) { return e.kind == L'F' && same_ci(e.id, res.path); });
    }
    save_recent();
}

static bool is_photo_ext(const wchar_t *ext) {
    if (!ext || !*ext) return false;
    static const wchar_t *const kPhotoExts[] = {L".png", L".jpg", L".jpeg", L".bmp", L".gif", L".webp", L".ico", L".tif", L".tiff", L".heic", L".svg"};
    for (const wchar_t *e : kPhotoExts)
        if (lstrcmpiW(ext, e) == 0) return true;
    return false;
}

static HICON shell_icon(const std::wstring &path) {
    SHFILEINFOW info{};
    auto list = reinterpret_cast<HIMAGELIST>(SHGetFileInfoW(path.c_str(), 0, &info, sizeof info, SHGFI_SYSICONINDEX | SHGFI_LARGEICON));
    return list ? ImageList_GetIcon(list, info.iIcon, ILD_NORMAL) : nullptr;
}

static void scan_dir(std::vector<LocalFile> &out, const std::wstring &dir, int depth, int max_items) {
    if (static_cast<int>(out.size()) >= max_items || depth < 0) return;
    WIN32_FIND_DATAW f{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (static_cast<int>(out.size()) >= max_items) break;
        if (f.cFileName[0] == L'.') continue;
        if (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        const std::wstring name = f.cFileName;
        const std::wstring full = dir + L"\\" + name;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            out.push_back({LocalFile::Type::Folder, name, full, dir, shell_icon(full)});
            if (depth > 0) scan_dir(out, full, depth - 1, max_items);
        } else {
            const wchar_t *ext = PathFindExtensionW(name.c_str());
            if (lstrcmpiW(ext, L".lnk") == 0 || lstrcmpiW(ext, L".ini") == 0) continue;
            LocalFile::Type t = is_photo_ext(ext) ? LocalFile::Type::Photo : LocalFile::Type::Document;
            out.push_back({t, name, full, dir, shell_icon(full)});
        }
    } while (FindNextFileW(h, &f));
    FindClose(h);
}

static std::vector<LocalFile> *scan_user_files() {
    auto *out = new std::vector<LocalFile>();
    static const KNOWNFOLDERID kRoots[] = {FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_Downloads, FOLDERID_Pictures};
    std::vector<std::wstring> scanned;
    for (const KNOWNFOLDERID &id : kRoots) {
        PWSTR path = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)) && path) {
            std::wstring p = path;
            CoTaskMemFree(path);
            bool dup = std::any_of(scanned.begin(), scanned.end(), [&](const std::wstring &s) { return same_ci(s, p); });
            if (!dup) {
                scanned.push_back(p);
                scan_dir(*out, p, 1, 450);
            }
        }
    }
    return out;
}

static void copy_text_to_clipboard(const std::wstring &text) {
    if (text.empty() || !OpenClipboard(g_window)) return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void *dst = GlobalLock(mem)) {
            memcpy(dst, text.c_str(), bytes);
            GlobalUnlock(mem);
            SetClipboardData(CF_UNICODETEXT, mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
}

static void open_file_location(const std::wstring &path) {
    if (path.empty()) return;
    ui::open(L"explorer.exe", (L"/select,\"" + path + L"\"").c_str());
}

static void show_properties(const std::wstring &path) {
    if (path.empty()) return;
    SHELLEXECUTEINFOW sei{sizeof sei};
    sei.fMask = SEE_MASK_INVOKEIDLIST;
    sei.hwnd = g_window;
    sei.lpVerb = L"properties";
    sei.lpFile = path.c_str();
    sei.nShow = SW_SHOW;
    ShellExecuteExW(&sei);
}

static bool is_start_pinned(int app_idx) {
    return std::any_of(g_start_pins.begin(), g_start_pins.end(), [&](const std::wstring &p) { return app_index_of(p) == app_idx; });
}

static void toggle_start_pin(int app_idx) {
    if (app_idx < 0 || app_idx >= static_cast<int>(g_apps.size())) return;
    if (is_start_pinned(app_idx)) {
        std::erase_if(g_start_pins, [&](const std::wstring &p) { return app_index_of(p) == app_idx; });
    } else {
        g_start_pins.push_back(g_apps[app_idx].path);
    }
    programs::set_pins(g_start_pins);
    if (HWND sw = FindWindowW(L"PntStart", nullptr)) PostMessageW(sw, start::kPinned, 0, 0);
}

static int match_rank(const std::wstring &haystack, const std::wstring &needle) {
    if (needle.empty()) return 0;
    for (const wchar_t *locale : {static_cast<const wchar_t *>(LOCALE_NAME_USER_DEFAULT), static_cast<const wchar_t *>(LOCALE_NAME_INVARIANT)}) {
        SetLastError(0);
        int at = FindNLSStringEx(locale, FIND_FROMSTART | LINGUISTIC_IGNORECASE, haystack.c_str(), -1, needle.c_str(), -1, nullptr, nullptr, nullptr, 0);
        if (at >= 0 || !GetLastError()) return at;
    }
    return -1;
}

static std::wstring trimmed_query() {
    std::wstring q = g_query;
    while (!q.empty() && iswspace(q.back())) q.pop_back();
    while (!q.empty() && iswspace(q.front())) q.erase(q.begin());
    return q;
}

static const wchar_t *tab_label(Tab t) {
    switch (t) {
        case Tab::Apps: return text_of(Text::SearchApps);
        case Tab::Documents: return text_of(Text::SearchDocs);
        case Tab::Settings: return text_of(Text::SearchSettings);
        case Tab::Folders: return text_of(Text::SearchFolders);
        case Tab::Photos: return text_of(Text::SearchPhotos);
        default: return text_of(Text::SearchAll);
    }
}

static const wchar_t *type_label(Result::Kind k) {
    switch (k) {
        case Result::Kind::App: return text_of(Text::SearchTypeApp);
        case Result::Kind::Setting: return text_of(Text::SearchTypeSetting);
        case Result::Kind::Document: return text_of(Text::SearchTypeDoc);
        case Result::Kind::Folder: return text_of(Text::SearchTypeFolder);
        case Result::Kind::Photo: return text_of(Text::SearchTypePhoto);
        default: return text_of(Text::SearchRun);
    }
}

static std::wstring setting_name(int idx) {
    return kSettings[idx].open_taskbar_settings ? std::wstring(text_of(Text::TaskbarSettings)) : std::wstring(kSettings[idx].name);
}

static void build_preview_actions() {
    g_actions.clear();
    if (g_query.empty() || !two_pane() || g_selected < 0 || g_selected >= static_cast<int>(g_results.size())) return;
    const Result &res = g_results[g_selected];
    const RECT rp = right_pane();
    g_preview_card = rp;

    int y = rp.top + px(164);
    const int row_h = px(38), left = rp.left + px(16), right = rp.right - px(16);
    auto add = [&](PreviewAction::Id id, wchar_t glyph, const wchar_t *lbl) {
        if (y + row_h > rp.bottom - px(8)) return;
        g_actions.push_back({id, {left, y, right, y + row_h}, glyph, lbl});
        y += row_h + px(2);
    };

    add(PreviewAction::Id::Open, 0xE8A7, text_of(Text::Open));
    if (res.kind == Result::Kind::App && res.index >= 0 && res.index < static_cast<int>(g_apps.size())) {
        const Program &p = g_apps[res.index];
        const bool has_file = !p.path.empty() && p.place.empty();
        if (programs::can_limit(p)) add(PreviewAction::Id::NoAdmin, 0xE7EF, text_of(Text::NoAdmin));
        if (has_file) add(PreviewAction::Id::OpenLocation, 0xE8B7, text_of(Text::SearchOpenLoc));
        std::wstring pin_lbl = strip_mnemonic(ui::word(is_start_pinned(res.index) ? ui::Word::Unpin : ui::Word::Pin));
        add(PreviewAction::Id::ToggleStartPin, 0xE718, pin_lbl.c_str());
        if (has_file) {
            const bool on_bar = taskbar::is_pinned(p.path, p.target);
            add(PreviewAction::Id::ToggleBarPin, 0xE840, text_of(on_bar ? Text::UnpinFromTaskbar : Text::PinToTaskbar));
        }
        if (!find_uninstall_command(p).empty()) {
            add(PreviewAction::Id::Uninstall, 0xE74D, text_of(Text::Uninstall));
        }
        if (has_file) {
            add(PreviewAction::Id::CopyPath, 0xE8C8, text_of(Text::SearchCopyPath));
            add(PreviewAction::Id::Properties, 0xE946, text_of(Text::SearchProperties));
        }
    } else if (res.kind == Result::Kind::Document || res.kind == Result::Kind::Folder || res.kind == Result::Kind::Photo) {
        if (!res.path.empty()) {
            add(PreviewAction::Id::OpenLocation, 0xE8B7, text_of(Text::SearchOpenLoc));
            add(PreviewAction::Id::CopyPath, 0xE8C8, text_of(Text::SearchCopyPath));
            add(PreviewAction::Id::Properties, 0xE946, text_of(Text::SearchProperties));
        }
    }
}

static void layout_tabs() {
    Canvas measure(1, 1);
    SelectObject(measure.dc, ui::font(12, true));
    int x = px(58);
    const int top = px(62), bot = px(90), max_x = g_size.cx - px(62);
    for (int i = 0; i < static_cast<int>(Tab::Count); ++i) {
        const wchar_t *lbl = tab_label(static_cast<Tab>(i));
        SIZE sz{};
        GetTextExtentPoint32W(measure.dc, lbl, lstrlenW(lbl), &sz);
        int w = sz.cx + px(26);
        if (x + w > max_x) {
            g_tab_rects[i] = {};
        } else {
            g_tab_rects[i] = {x, top, x + w, bot};
            x += w + px(6);
        }
    }
}

static void rebuild() {
    const RECT work = ui::work_area();
    g_size = {
        std::min<int>(px(720), std::max<int>(px(340), work.right - work.left - px(24))),
        std::min<int>(px(640), std::max<int>(px(300), work.bottom - work.top - px(24))),
    };
    g_results.clear();
    g_headers.clear();
    g_chips.clear();
    g_top_apps.clear();
    g_actions.clear();
    g_autocomplete.clear();

    const std::wstring q = trimmed_query();
    const RECT lp = left_pane();
    const int lw = lp.right - lp.left;
    int y = 0;

    if (q.empty()) {
        // HOME STATE: Left = Recent list; Right = Quick searches chips + Top apps 3x2 grid.
        std::vector<int> used_apps;
        std::vector<int> used_settings;
        for (const RecentEntry &e : g_recent) {
            if (g_results.size() >= 14) break;
            if (e.kind == L'A') {
                int ai = app_index_of(e.id);
                if (ai >= 0 && std::find(used_apps.begin(), used_apps.end(), ai) == used_apps.end()) {
                    used_apps.push_back(ai);
                    const Program &p = g_apps[ai];
                    g_results.push_back({Result::Kind::App, ai, p.name, type_label(Result::Kind::App),
                                         !p.target.empty() ? p.target : p.path, p.icon, 0, {px(4), y, lw - px(4), y + px(38)}, false, true});
                    y += px(40);
                }
            } else if (e.kind == L'S') {
                int si = setting_index_of(e.id);
                if (si >= 0 && std::find(used_settings.begin(), used_settings.end(), si) == used_settings.end()) {
                    used_settings.push_back(si);
                    g_results.push_back({Result::Kind::Setting, si, setting_name(si), type_label(Result::Kind::Setting),
                                         L"", nullptr, kSettings[si].glyph, {px(4), y, lw - px(4), y + px(38)}, false, true});
                    y += px(40);
                }
            } else if (e.kind == L'F') {
                int fi = file_index_of(e.id);
                if (fi >= 0) {
                    const LocalFile &lf = g_files[fi];
                    Result::Kind k = lf.type == LocalFile::Type::Folder ? Result::Kind::Folder
                                   : (lf.type == LocalFile::Type::Photo ? Result::Kind::Photo : Result::Kind::Document);
                    g_results.push_back({k, fi, lf.name, type_label(k), lf.path, lf.icon, 0, {px(4), y, lw - px(4), y + px(38)}, false, true});
                    y += px(40);
                }
            }
        }
        // Backfill Recent with recently installed and available apps so the column feels complete immediately.
        for (int ai : programs::recent(g_apps)) {
            if (g_results.size() >= 12) break;
            if (ai < 0 || ai >= static_cast<int>(g_apps.size())) continue;
            if (std::find(used_apps.begin(), used_apps.end(), ai) != used_apps.end()) continue;
            used_apps.push_back(ai);
            const Program &p = g_apps[ai];
            g_results.push_back({Result::Kind::App, ai, p.name, type_label(Result::Kind::App),
                                 !p.target.empty() ? p.target : p.path, p.icon, 0, {px(4), y, lw - px(4), y + px(38)}, false, false});
            y += px(40);
        }
        for (int ai = 0; ai < static_cast<int>(g_apps.size()) && g_results.size() < 12; ++ai) {
            if (std::find(used_apps.begin(), used_apps.end(), ai) != used_apps.end()) continue;
            used_apps.push_back(ai);
            const Program &p = g_apps[ai];
            g_results.push_back({Result::Kind::App, ai, p.name, type_label(Result::Kind::App),
                                 !p.target.empty() ? p.target : p.path, p.icon, 0, {px(4), y, lw - px(4), y + px(38)}, false, false});
            y += px(40);
        }

        if (two_pane()) {
            const RECT rp = right_pane();
            const int card_top = rp.top + px(32);
            Canvas measure(1, 1);
            SelectObject(measure.dc, ui::font(11));
            int cx = rp.left + px(14), cy = card_top + px(14);
            const int chip_h = px(32), cgap = px(8);
            int rows = 1;
            for (int i = 0; i < static_cast<int>(ARRAYSIZE(kSettings)); ++i) {
                if (!kSettings[i].quick_chip) continue;
                std::wstring lbl = setting_name(i);
                SIZE sz{};
                GetTextExtentPoint32W(measure.dc, lbl.c_str(), static_cast<int>(lbl.size()), &sz);
                int cw = sz.cx + px(28);
                if (cx > rp.left + px(14) && cx + cw > rp.right - px(14)) {
                    cx = rp.left + px(14);
                    cy += chip_h + cgap;
                    if (++rows > 3) break;
                }
                if (cx + cw <= rp.right - px(14)) {
                    g_chips.push_back({{cx, cy, cx + cw, cy + chip_h}, i, std::move(lbl)});
                    cx += cw + cgap;
                }
            }
            const int card_bot = (g_chips.empty() ? card_top + px(48) : g_chips.back().rect.bottom + px(14));
            g_quick_card = {rp.left, card_top, rp.right, card_bot};

            // Top apps 3x2 grid below Quick searches.
            const int top_y = card_bot + px(44);
            const int cols = 3, tgap = px(10);
            const int tw = (rp.right - rp.left - (cols - 1) * tgap) / cols;
            const int th = px(94);
            std::vector<int> picked;
            for (const std::wstring &pin : g_start_pins) {
                int ai = app_index_of(pin);
                if (ai >= 0 && std::find(picked.begin(), picked.end(), ai) == picked.end()) {
                    picked.push_back(ai);
                    if (picked.size() >= 6) break;
                }
            }
            for (int ai = 0; ai < static_cast<int>(g_apps.size()) && picked.size() < 6; ++ai) {
                if (std::find(picked.begin(), picked.end(), ai) == picked.end()) picked.push_back(ai);
            }
            for (size_t i = 0; i < picked.size(); ++i) {
                int ai = picked[i];
                int col = static_cast<int>(i) % cols, row = static_cast<int>(i) / cols;
                int x0 = rp.left + col * (tw + tgap), y0 = top_y + row * (th + tgap);
                if (y0 + th > rp.bottom) break;
                const Program &p = g_apps[ai];
                g_top_apps.push_back({Result::Kind::App, ai, p.name, type_label(Result::Kind::App),
                                      !p.target.empty() ? p.target : p.path, p.icon, 0, {x0, y0, x0 + tw, y0 + th}, false, false});
            }
        }
    } else {
        // RESULTS STATE: Filter pills + Best match + Grouped sections (left) + Detail preview card (right).
        layout_tabs();
        struct Scored { int rank; Result res; };
        std::vector<Scored> apps_m, settings_m, docs_m, folders_m, photos_m;

        if (g_tab == Tab::All || g_tab == Tab::Apps) {
            for (int i = 0; i < static_cast<int>(g_apps.size()); ++i) {
                int r1 = match_rank(g_apps[i].name, q);
                int r2 = r1 >= 0 ? -1 : match_rank(g_apps[i].also, q);
                if (r1 >= 0 || r2 >= 0) {
                    int rank = r1 >= 0 ? r1 : (500 + r2);
                    const Program &p = g_apps[i];
                    apps_m.push_back({rank, {Result::Kind::App, i, p.name, type_label(Result::Kind::App),
                                             !p.target.empty() ? p.target : p.path, p.icon, 0, {}, false, false}});
                }
            }
        }
        if (g_tab == Tab::All || g_tab == Tab::Settings) {
            for (int i = 0; i < static_cast<int>(ARRAYSIZE(kSettings)); ++i) {
                std::wstring nm = setting_name(i);
                int r1 = match_rank(nm, q);
                int r2 = r1 >= 0 ? -1 : match_rank(kSettings[i].keywords, q);
                if (r1 >= 0 || r2 >= 0) {
                    int rank = r1 >= 0 ? (8 + r1) : (550 + r2);
                    settings_m.push_back({rank, {Result::Kind::Setting, i, nm, type_label(Result::Kind::Setting),
                                                 L"", nullptr, kSettings[i].glyph, {}, false, false}});
                }
            }
        }
        if (g_tab == Tab::All || g_tab == Tab::Documents || g_tab == Tab::Folders || g_tab == Tab::Photos) {
            for (int i = 0; i < static_cast<int>(g_files.size()); ++i) {
                const LocalFile &lf = g_files[i];
                if (g_tab == Tab::Documents && lf.type != LocalFile::Type::Document) continue;
                if (g_tab == Tab::Folders && lf.type != LocalFile::Type::Folder) continue;
                if (g_tab == Tab::Photos && lf.type != LocalFile::Type::Photo) continue;
                int r1 = match_rank(lf.name, q);
                if (r1 >= 0) {
                    Result::Kind k = lf.type == LocalFile::Type::Folder ? Result::Kind::Folder
                                   : (lf.type == LocalFile::Type::Photo ? Result::Kind::Photo : Result::Kind::Document);
                    Scored sc{20 + r1, {k, i, lf.name, type_label(k), lf.path, lf.icon, 0, {}, false, false}};
                    if (lf.type == LocalFile::Type::Folder) folders_m.push_back(std::move(sc));
                    else if (lf.type == LocalFile::Type::Photo) photos_m.push_back(std::move(sc));
                    else docs_m.push_back(std::move(sc));
                }
            }
        }

        auto by_rank = [](const Scored &a, const Scored &b) {
            return a.rank != b.rank ? a.rank < b.rank : lstrcmpiW(a.res.title.c_str(), b.res.title.c_str()) < 0;
        };
        std::sort(apps_m.begin(), apps_m.end(), by_rank);
        std::sort(settings_m.begin(), settings_m.end(), by_rank);
        std::sort(docs_m.begin(), docs_m.end(), by_rank);
        std::sort(folders_m.begin(), folders_m.end(), by_rank);
        std::sort(photos_m.begin(), photos_m.end(), by_rank);

        // Pick single overall Best Match across active buckets.
        const Scored *best = nullptr;
        for (const auto *vec : {&apps_m, &settings_m, &folders_m, &docs_m, &photos_m}) {
            if (!vec->empty() && (!best || (*vec)[0].rank < best->rank)) best = &(*vec)[0];
        }

        if (best) {
            // Inline autocomplete suffix when Best Match starts with the typed query.
            if (best->res.title.size() > g_query.size() && match_rank(best->res.title, g_query) == 0) {
                g_autocomplete = best->res.title.substr(g_query.size());
            }
            g_headers.push_back({{px(4), y, lw - px(4), y + px(28)}, text_of(Text::SearchBestMatch), 0, Tab::All, false});
            y += px(30);
            Result bm = best->res;
            bm.best_match = true;
            bm.rect = {px(4), y, lw - px(4), y + px(58)};
            g_results.push_back(std::move(bm));
            y += px(66);
        }

        auto emit_group = [&](const std::vector<Scored> &vec, Tab t) {
            if (vec.empty()) return;
            const bool capped = (g_tab == Tab::All);
            g_headers.push_back({{px(4), y, lw - px(4), y + px(30)}, tab_label(t), static_cast<int>(vec.size()), t, capped});
            y += px(32);
            const size_t limit = capped ? std::min<size_t>(vec.size(), 4) : vec.size();
            for (size_t i = 0; i < limit; ++i) {
                Result r = vec[i].res;
                r.rect = {px(4), y, lw - px(4), y + px(38)};
                g_results.push_back(std::move(r));
                y += px(40);
            }
            y += px(8);
        };

        emit_group(apps_m, Tab::Apps);
        emit_group(settings_m, Tab::Settings);
        emit_group(docs_m, Tab::Documents);
        emit_group(folders_m, Tab::Folders);
        emit_group(photos_m, Tab::Photos);

        if (g_tab == Tab::All) {
            g_results.push_back({Result::Kind::RunCommand, -1, q, type_label(Result::Kind::RunCommand), q, nullptr, 0xE756,
                                 {px(4), y, lw - px(4), y + px(42)}, false, false});
            y += px(46);
        }
    }

    g_content_h = y;
    const int max_scroll = std::max<int>(0, g_content_h - (lp.bottom - lp.top));
    g_scroll = std::clamp(g_scroll, 0, max_scroll);
    if (g_results.empty()) g_selected = -1;
    else g_selected = std::clamp(g_selected, 0, static_cast<int>(g_results.size()) - 1);
    build_preview_actions();
}

static POINT anchor_pos(int pw, int ph) {
    const RECT work = ui::work_area();
    const int gap = px(12);
    int x = taskbar::in_the_middle()
        ? std::max<int>(work.left + gap, (work.left + work.right - pw) / 2)
        : (Canvas::from_right ? GetSystemMetrics(SM_CXSCREEN) - work.right : work.left) + gap;
    int y = work.bottom - gap - ph;
    x = std::clamp<int>(x, work.left + px(4), std::max<int>(work.left + px(4), work.right - pw - px(4)));
    y = std::clamp<int>(y, work.top + px(4), std::max<int>(work.top + px(4), work.bottom - ph - px(4)));
    return {x, y};
}

static void place() {
    if (!g_shown || !g_frame) return;
    POINT pt = anchor_pos(g_frame->width, g_frame->height);
    ui::slide_panel(*g_frame, g_window, pt.x, pt.y + g_frame->height + px(12), g_opened);
}

static void draw() {
    if (!g_shown) return;
    const int w = g_size.cx, h = g_size.cy;
    if (w <= 0 || h <= 0) return;
    g_frame = std::make_unique<Canvas>(w, h);
    Canvas &c = *g_frame;
    c.fill({0, 0, w, h}, ui::kPanel);

    // Search input box with inline autocomplete suffix.
    const RECT box = input_rect();
    const int rad = (box.bottom - box.top) / 2;
    c.round(box, rad, ui::kBorder);
    c.round({box.left + 1, box.top + 1, box.right - 1, box.bottom - 1}, rad - 1, ui::kField);
    c.symbol(0xE721, {box.left + px(10), box.top, box.left + px(38), box.bottom}, ui::kAccent, 14);

    RECT tr{box.left + px(42), box.top, g_query.empty() ? box.right - px(16) : box.right - px(38), box.bottom};
    SIZE typed{};
    SelectObject(c.dc, ui::font(13));
    GetTextExtentPoint32W(c.dc, g_query.c_str(), static_cast<int>(g_query.size()), &typed);
    if (g_query.empty()) {
        c.text(ui::word(ui::Word::SearchHint), tr, ui::kFaint, ui::font(13));
    } else {
        c.text(g_query.c_str(), tr, ui::kText, ui::font(13));
        if (!g_autocomplete.empty() && tr.left + typed.cx < tr.right - px(8)) {
            c.text(g_autocomplete.c_str(), {tr.left + typed.cx, tr.top, tr.right, tr.bottom}, ui::kFaint, ui::font(13));
        }
        RECT cr = clear_rect();
        if (g_hover_clear) c.round(cr, px(12), ui::kHover);
        c.symbol(0xE711, cr, ui::kFaint, 10);
    }
    const int caret_x = std::min<int>(tr.left + typed.cx, tr.right);
    SetCaretPos(Canvas::from_right ? w - 1 - caret_x : caret_x, box.top + px(9));

    // Top-right options button ("...")
    const RECT mr = more_rect();
    if (g_hover_more) c.round(mr, px(14), ui::kHover);
    c.symbol(0xE712, mr, ui::kFaint, 14);

    const RECT lp = left_pane();
    if (g_query.empty()) {
        // Left header: "Recent"
        c.text(text_of(Text::SearchRecent), {lp.left + px(6), px(62), lp.right, px(90)}, ui::kText, ui::font(13, true));
    } else {
        // Results filter bar: Back arrow + filter pills (All, Apps, Documents, Settings, Folders, Photos).
        const RECT br = back_rect();
        if (g_hover_back) c.round(br, px(14), ui::kHover);
        c.symbol(0xE72B, br, ui::kText, 13);

        for (int i = 0; i < static_cast<int>(Tab::Count); ++i) {
            const RECT &r = g_tab_rects[i];
            if (r.right <= r.left) continue;
            const bool active = static_cast<int>(g_tab) == i;
            if (active) {
                c.round(r, px(14), ui::kAccent);
            } else {
                c.round(r, px(14), ui::kBorder);
                c.round({r.left + 1, r.top + 1, r.right - 1, r.bottom - 1}, px(13), g_hover_tab == i ? ui::kHover : ui::kField);
            }
            c.text(tab_label(static_cast<Tab>(i)), r, active ? accent_fg() : ui::kText, ui::font(12, active), DT_CENTER);
        }
    }

    // Left scrollable list viewport.
    const int vw = lp.right - lp.left, vh = lp.bottom - lp.top;
    Canvas list(vw, vh);
    list.fill({0, 0, vw, vh}, ui::kPanel);

    for (int i = 0; i < static_cast<int>(g_headers.size()); ++i) {
        const SectionHeader &sh = g_headers[i];
        RECT r = sh.rect;
        OffsetRect(&r, 0, -g_scroll);
        if (r.bottom <= 0 || r.top >= vh) continue;
        if (sh.clickable && i == g_hover_hdr) list.round(r, px(6), ui::kHover);
        std::wstring txt = sh.label;
        if (sh.count > 0) txt += L"   " + std::to_wstring(sh.count);
        list.text(txt.c_str(), {r.left + px(6), r.top, r.right - px(24), r.bottom}, ui::kText, ui::font(12, true));
        if (sh.clickable) list.symbol(0xE76C, {r.right - px(22), r.top, r.right - px(4), r.bottom}, ui::kFaint, 10);
    }

    if (g_results.empty() && !g_query.empty()) {
        list.text(ui::word(ui::Word::NoMatch), {0, px(24), vw, px(64)}, ui::kFaint, ui::font(12), DT_CENTER);
    } else {
        for (int i = 0; i < static_cast<int>(g_results.size()); ++i) {
            const Result &res = g_results[i];
            RECT r = res.rect;
            OffsetRect(&r, 0, -g_scroll);
            if (r.bottom <= 0 || r.top >= vh) continue;
            const bool sel = !g_query.empty() && (i == g_selected);
            const bool hov = (i == g_hover_left);

            if (res.best_match) {
                list.round(r, px(8), sel ? ui::kActive : (hov ? ui::kHover : ui::kField));
                if (sel) list.round({r.left + px(2), r.top + px(14), r.left + px(5), r.bottom - px(14)}, px(2), ui::kAccent);
                const int isz = px(28);
                if (res.icon) list.icon(res.icon, r.left + px(14), (r.top + r.bottom - isz) / 2, isz);
                else if (res.glyph) list.symbol(res.glyph, {r.left + px(12), r.top, r.left + px(44), r.bottom}, ui::kAccent, 18);
                const int right_edge = (two_pane() && !sel) ? r.right - px(34) : r.right - px(10);
                list.text(res.title.c_str(), {r.left + px(52), r.top + px(8), right_edge, r.top + px(30)}, ui::kText, ui::font(12, true));
                list.text(res.subtitle.c_str(), {r.left + px(52), r.top + px(30), right_edge, r.bottom - px(8)}, ui::kFaint, ui::font(10));
                if (two_pane() && !sel) {
                    list.symbol(0xE76C, {r.right - px(30), r.top, r.right - px(6), r.bottom}, ui::kFaint, 11);
                }
            } else {
                if (sel) list.round(r, px(6), ui::kActive);
                else if (hov) list.round(r, px(6), ui::kHover);
                if (sel) list.round({r.left + px(2), r.top + px(9), r.left + px(5), r.bottom - px(9)}, px(2), ui::kAccent);
                const int isz = px(22);
                if (res.icon) list.icon(res.icon, r.left + px(10), (r.top + r.bottom - isz) / 2, isz);
                else if (res.glyph) list.symbol(res.glyph, {r.left + px(8), r.top, r.left + px(34), r.bottom}, ui::kAccent, 15);
                const bool show_prev = !g_query.empty() && two_pane() && !sel && hov;
                list.text(res.title.c_str(), {r.left + px(42), r.top, show_prev ? r.right - px(30) : r.right - px(10), r.bottom}, ui::kText, ui::font(12, sel));
                if (show_prev) {
                    list.symbol(0xE76C, {r.right - px(28), r.top, r.right - px(6), r.bottom}, ui::kFaint, 10);
                }
            }
        }
    }
    c.insert(list, lp.left, lp.top);

    if (g_content_h > vh) {
        const RECT tr = sb_track();
        const RECT th = sb_thumb();
        const bool active = g_sb_drag || g_hover_sb;
        if (active) c.round({tr.right - px(8), tr.top, tr.right - px(1), tr.bottom}, px(3), ui::kField, 180);
        const int x0 = active ? tr.right - px(7) : tr.right - px(5);
        const int x1 = active ? tr.right - px(2) : tr.right - px(2);
        const COLORREF col = g_sb_drag ? ui::kAccent : ui::kFaint;
        c.round({x0, th.top, x1, th.bottom}, active ? px(3) : px(1), col, active ? 230 : 160);
    }

    // Right pane rendering (Home: Quick searches + Top apps; Results: Detail Preview Card).
    if (two_pane()) {
        const RECT rp = right_pane();
        if (g_query.empty()) {
            c.text(text_of(Text::SearchQuick), {rp.left + px(2), rp.top, rp.right - px(40), rp.top + px(26)}, ui::kText, ui::font(13, true));
            c.round(g_quick_card, px(10), ui::kBorder);
            c.round({g_quick_card.left + 1, g_quick_card.top + 1, g_quick_card.right - 1, g_quick_card.bottom - 1}, px(9), ui::kField);

            for (int i = 0; i < static_cast<int>(g_chips.size()); ++i) {
                const QuickChip &ch = g_chips[i];
                c.round(ch.rect, px(16), i == g_hover_chip ? ui::kActive : ui::kHover);
                c.text(ch.label.c_str(), ch.rect, ui::kText, ui::font(11), DT_CENTER);
            }

            const int top_lbl_y = g_quick_card.bottom + px(14);
            c.text(text_of(Text::SearchTopApps), {rp.left + px(2), top_lbl_y, rp.right, top_lbl_y + px(26)}, ui::kText, ui::font(13, true));
            for (int i = 0; i < static_cast<int>(g_top_apps.size()); ++i) {
                const Result &ta = g_top_apps[i];
                const RECT &r = ta.rect;
                c.round(r, px(8), i == g_hover_top ? ui::kAccent : ui::kBorder);
                c.round({r.left + 1, r.top + 1, r.right - 1, r.bottom - 1}, px(7), i == g_hover_top ? ui::kHover : ui::kField);
                const int isz = px(32);
                if (ta.icon) c.icon(ta.icon, (r.left + r.right - isz) / 2, r.top + px(16), isz);
                c.text(ta.title.c_str(), {r.left + px(8), r.top + px(56), r.right - px(8), r.bottom - px(8)}, ui::kText, ui::font(11), DT_CENTER);
            }
        } else if (g_selected >= 0 && g_selected < static_cast<int>(g_results.size())) {
            const Result &res = g_results[g_selected];
            const RECT &pc = g_preview_card;
            c.round(pc, px(10), ui::kBorder);
            c.round({pc.left + 1, pc.top + 1, pc.right - 1, pc.bottom - 1}, px(9), ui::kField);

            const int isz = px(48);
            const int cx = (pc.left + pc.right) / 2;
            if (res.icon) c.icon(res.icon, cx - isz / 2, pc.top + px(24), isz);
            else if (res.glyph) c.symbol(res.glyph, {pc.left, pc.top + px(20), pc.right, pc.top + px(74)}, ui::kAccent, 32);

            c.text(res.title.c_str(), {pc.left + px(16), pc.top + px(80), pc.right - px(16), pc.top + px(108)}, ui::kText, ui::font(15, true), DT_CENTER);
            c.text(res.subtitle.c_str(), {pc.left + px(16), pc.top + px(108), pc.right - px(16), pc.top + px(128)}, ui::kFaint, ui::font(11), DT_CENTER);
            if (!res.path.empty()) {
                c.text(res.path.c_str(), {pc.left + px(18), pc.top + px(128), pc.right - px(18), pc.top + px(146)}, ui::kFaint, ui::font(10), DT_CENTER);
            }

            c.fill({pc.left + px(16), pc.top + px(152), pc.right - px(16), pc.top + px(153)}, ui::kBorder);

            for (int i = 0; i < static_cast<int>(g_actions.size()); ++i) {
                const PreviewAction &act = g_actions[i];
                if (i == g_hover_action) c.round(act.rect, px(6), ui::kHover);
                c.symbol(act.glyph, {act.rect.left + px(8), act.rect.top, act.rect.left + px(34), act.rect.bottom}, ui::kText, 14);
                c.text(act.label.c_str(), {act.rect.left + px(40), act.rect.top, act.rect.right - px(8), act.rect.bottom}, ui::kText, ui::font(12));
            }
        }
    }

    c.panel(px(8), ui::kBorder);
    place();
}

static void launch_result(const Result &res) {
    if (res.kind == Result::Kind::App && res.index >= 0 && res.index < static_cast<int>(g_apps.size())) {
        const Program p = g_apps[res.index];
        push_recent(L'A', p.path);
        hide();
        programs::start(p);
    } else if (res.kind == Result::Kind::Setting && res.index >= 0 && res.index < static_cast<int>(ARRAYSIZE(kSettings))) {
        const SettingEntry &se = kSettings[res.index];
        push_recent(L'S', se.name);
        hide();
        if (se.open_taskbar_settings) taskbar::open_settings();
        else if (se.file) ui::open(se.file, se.args);
    } else if (res.kind == Result::Kind::Document || res.kind == Result::Kind::Folder || res.kind == Result::Kind::Photo) {
        if (!res.path.empty()) {
            push_recent(L'F', res.path);
            hide();
            ui::open(res.path.c_str());
        }
    } else if (res.kind == Result::Kind::RunCommand && !res.title.empty()) {
        hide();
        ui::open(res.title.c_str());
    }
}

static void run_preview_action(PreviewAction::Id id) {
    if (g_selected < 0 || g_selected >= static_cast<int>(g_results.size())) return;
    const Result res = g_results[g_selected];
    switch (id) {
        case PreviewAction::Id::Open:
            launch_result(res);
            break;
        case PreviewAction::Id::NoAdmin:
            if (res.kind == Result::Kind::App && res.index >= 0 && res.index < static_cast<int>(g_apps.size())) {
                const Program p = g_apps[res.index];
                push_recent(L'A', p.path);
                hide();
                programs::start_limited(p);
            }
            break;
        case PreviewAction::Id::OpenLocation:
            hide();
            open_file_location(res.path);
            break;
        case PreviewAction::Id::ToggleStartPin:
            if (res.kind == Result::Kind::App) {
                toggle_start_pin(res.index);
                build_preview_actions();
                draw();
            }
            break;
        case PreviewAction::Id::ToggleBarPin:
            if (res.kind == Result::Kind::App && res.index >= 0 && res.index < static_cast<int>(g_apps.size())) {
                const Program &p = g_apps[res.index];
                taskbar::toggle_pin(p.path, p.name, p.target);
                build_preview_actions();
                draw();
            }
            break;
        case PreviewAction::Id::Uninstall:
            if (res.kind == Result::Kind::App && res.index >= 0 && res.index < static_cast<int>(g_apps.size())) {
                std::wstring cmd = find_uninstall_command(g_apps[res.index]);
                if (!cmd.empty()) {
                    hide();
                    run_uninstall_command(cmd);
                }
            }
            break;
        case PreviewAction::Id::CopyPath:
            copy_text_to_clipboard(res.path);
            break;
        case PreviewAction::Id::Properties:
            show_properties(res.path);
            break;
    }
}

static void more_menu(POINT at) {
    std::vector<FluentEntry> items = {
        {1, 0xE74D, text_of(Text::SearchClearRecent), false},
        {0, 0, L"", true},
        {2, 0xE713, text_of(Text::TaskbarSettings), false},
    };
    UINT cmd = show_fluent_menu(std::move(items), at, true);
    if (cmd == 1) {
        g_recent.clear();
        save_recent();
        rebuild();
        draw();
    } else if (cmd == 2) {
        hide();
        taskbar::open_settings();
    }
}

static void context_menu(const Result &res, POINT at) {
    const bool is_app = (res.kind == Result::Kind::App && res.index >= 0 && res.index < static_cast<int>(g_apps.size()));
    const bool has_file = !res.path.empty() && (!is_app || g_apps[res.index].place.empty());
    const std::wstring uninst_cmd = is_app ? find_uninstall_command(g_apps[res.index]) : L"";

    std::vector<FluentEntry> items;
    items.push_back({1, 0xE8A7, text_of(Text::Open), false});
    if (is_app) {
        const Program &p = g_apps[res.index];
        if (programs::can_limit(p)) items.push_back({2, 0xE7EF, text_of(Text::NoAdmin), false});
        if (has_file) items.push_back({5, 0xE8B7, text_of(Text::SearchOpenLoc), false});
        items.push_back({0, 0, L"", true});
        const bool sp = is_start_pinned(res.index);
        items.push_back({3, sp ? static_cast<wchar_t>(0xE77A) : static_cast<wchar_t>(0xE718),
                         strip_mnemonic(ui::word(sp ? ui::Word::Unpin : ui::Word::Pin)), false});
        if (has_file) {
            const bool on_bar = taskbar::is_pinned(p.path, p.target);
            items.push_back({4, on_bar ? static_cast<wchar_t>(0xE77A) : static_cast<wchar_t>(0xE840),
                             text_of(on_bar ? Text::UnpinFromTaskbar : Text::PinToTaskbar), false});
        }
        if (!uninst_cmd.empty()) items.push_back({9, 0xE74D, text_of(Text::Uninstall), false});
        if (has_file) {
            items.push_back({0, 0, L"", true});
            items.push_back({6, 0xE8C8, text_of(Text::SearchCopyPath), false});
            items.push_back({7, 0xE946, text_of(Text::SearchProperties), false});
        }
    } else if (has_file) {
        items.push_back({5, 0xE8B7, text_of(Text::SearchOpenLoc), false});
        items.push_back({0, 0, L"", true});
        items.push_back({6, 0xE8C8, text_of(Text::SearchCopyPath), false});
        items.push_back({7, 0xE946, text_of(Text::SearchProperties), false});
    }
    if (res.from_recent) {
        items.push_back({0, 0, L"", true});
        items.push_back({8, 0xE711, text_of(Text::SearchRemoveRecent), false});
    }

    UINT cmd = show_fluent_menu(std::move(items), at);
    if (cmd == 1) {
        launch_result(res);
    } else if (cmd == 2 && is_app) {
        const Program p = g_apps[res.index];
        push_recent(L'A', p.path);
        hide();
        programs::start_limited(p);
    } else if (cmd == 3 && is_app) {
        toggle_start_pin(res.index);
        rebuild();
        draw();
    } else if (cmd == 4 && is_app) {
        const Program &p = g_apps[res.index];
        taskbar::toggle_pin(p.path, p.name, p.target);
        build_preview_actions();
        draw();
    } else if (cmd == 5 && has_file) {
        hide();
        open_file_location(res.path);
    } else if (cmd == 6 && has_file) {
        copy_text_to_clipboard(res.path);
    } else if (cmd == 7 && has_file) {
        show_properties(res.path);
    } else if (cmd == 8 && res.from_recent) {
        remove_recent(res);
        rebuild();
        draw();
    } else if (cmd == 9 && !uninst_cmd.empty()) {
        hide();
        run_uninstall_command(uninst_cmd);
    }
}

static bool text_truncated(const std::wstring &s, int max_w, int pt, bool bold = false) {
    if (s.empty() || max_w <= 0) return false;
    Canvas m(1, 1);
    SelectObject(m.dc, ui::font(pt, bold));
    SIZE sz{};
    GetTextExtentPoint32W(m.dc, s.c_str(), static_cast<int>(s.size()), &sz);
    return sz.cx > max_w;
}

static int current_tip_key() {
    if (g_in_menu || g_dragging || g_sb_drag) return 0;
    if (g_hover_back) return 1;
    if (g_hover_clear) return 2;
    if (g_hover_more) return 3;
    if (g_hover_top >= 0 && g_hover_top < static_cast<int>(g_top_apps.size())) {
        const Result &ta = g_top_apps[g_hover_top];
        if (text_truncated(ta.title, ta.rect.right - ta.rect.left - px(16), 11)) return 100 + g_hover_top;
    }
    if (g_hover_left >= 0 && g_hover_left < static_cast<int>(g_results.size())) {
        const Result &res = g_results[g_hover_left];
        const int avail = res.rect.right - res.rect.left - (res.best_match ? px(66) : px(54));
        if (text_truncated(res.title, avail, 12, res.best_match)) return 200 + g_hover_left;
    }
    return 0;
}

static void cancel_tip() {
    g_tip_key = 0;
    KillTimer(g_window, kTipTimer);
    taskbar::hide_tip();
}

static void schedule_tip() {
    const int key = current_tip_key();
    if (key == g_tip_key) return;
    taskbar::hide_tip();
    KillTimer(g_window, kTipTimer);
    g_tip_key = key;
    if (key != 0) SetTimer(g_window, kTipTimer, 1000, nullptr);
}

static void show_scheduled_tip() {
    KillTimer(g_window, kTipTimer);
    if (!g_shown || g_in_menu || g_dragging || g_sb_drag || g_tip_key == 0) return;
    auto show_above = [](const RECT &r, const wchar_t *txt) {
        if (!txt || !*txt) return;
        POINT pt = Canvas::on_screen(g_window, {(r.left + r.right) / 2, r.top - px(4)});
        taskbar::show_tip(txt, pt.x, pt.y);
    };
    if (g_tip_key == 1 && g_hover_back) return show_above(back_rect(), text_of(Text::SearchAll));
    if (g_tip_key == 2 && g_hover_clear) return show_above(clear_rect(), text_of(Text::SearchClearRecent));
    if (g_tip_key == 3 && g_hover_more) return show_above(more_rect(), text_of(Text::TaskbarSettings));
    if (g_tip_key >= 100 && g_tip_key < 200 && g_hover_top == g_tip_key - 100 && g_hover_top < static_cast<int>(g_top_apps.size()))
        return show_above(g_top_apps[g_hover_top].rect, g_top_apps[g_hover_top].title.c_str());
    if (g_tip_key >= 200 && g_hover_left == g_tip_key - 200 && g_hover_left < static_cast<int>(g_results.size())) {
        const RECT lp = left_pane();
        RECT r = g_results[g_hover_left].rect;
        OffsetRect(&r, lp.left, lp.top - g_scroll);
        return show_above(r, g_results[g_hover_left].title.c_str());
    }
}

static void look() {
    if (!g_looking) {
        g_looking = true;
        HANDLE t = CreateThread(nullptr, 0, [](void *) -> DWORD {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            auto *all = programs::find();
            CoUninitialize();
            PostMessageW(g_window, kFound, 0, reinterpret_cast<LPARAM>(all));
            return 0;
        }, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    if (!g_looking_files) {
        g_looking_files = true;
        HANDLE t = CreateThread(nullptr, 0, [](void *) -> DWORD {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            auto *files = scan_user_files();
            CoUninitialize();
            PostMessageW(g_window, kFilesFound, 0, reinterpret_cast<LPARAM>(files));
            return 0;
        }, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
}

static int hit_left_result(POINT p) {
    const RECT lp = left_pane();
    if (!PtInRect(&lp, p)) return -1;
    POINT q{p.x - lp.left, p.y - lp.top + g_scroll};
    for (int i = 0; i < static_cast<int>(g_results.size()); ++i)
        if (PtInRect(&g_results[i].rect, q)) return i;
    return -1;
}

static int hit_left_header(POINT p) {
    const RECT lp = left_pane();
    if (!PtInRect(&lp, p)) return -1;
    POINT q{p.x - lp.left, p.y - lp.top + g_scroll};
    for (int i = 0; i < static_cast<int>(g_headers.size()); ++i)
        if (g_headers[i].clickable && PtInRect(&g_headers[i].rect, q)) return i;
    return -1;
}

static void ensure_visible(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_results.size())) return;
    const RECT lp = left_pane();
    const int vh = lp.bottom - lp.top;
    const RECT &r = g_results[idx].rect;
    if (r.top < g_scroll) g_scroll = r.top;
    else if (r.bottom > g_scroll + vh) g_scroll = r.bottom - vh;
    g_scroll = std::clamp(g_scroll, 0, std::max(0, g_content_h - vh));
}

bool shown() { return g_shown; }

void hide() {
    if (!g_shown) return;
    close_fmenu();
    cancel_tip();
    g_shown = false;
    g_dragging = false;
    g_sb_drag = false;
    g_hover_sb = false;
    KillTimer(g_window, kSlide);
    if (g_caret) {
        DestroyCaret();
        g_caret = false;
    }
    ShowWindow(g_window, SW_HIDE);
    Canvas(1, 1).show(g_window, 0, 0);
    g_frame.reset();
    taskbar::changed();
}

void fit() {
    if (!g_shown) return;
    rebuild();
    draw();
}

void open(const wchar_t *initial) {
    g_shown = true;
    g_query = initial ? initial : L"";
    g_tab = Tab::All;
    g_scroll = 0;
    g_selected = 0;
    g_hover_left = g_hover_hdr = g_hover_tab = g_hover_chip = g_hover_top = g_hover_action = -1;
    g_hover_back = g_hover_more = g_hover_clear = false;
    g_opened = GetTickCount64();
    g_start_pins = programs::pins();
    load_recent();
    rebuild();
    draw();
    ShowWindow(g_window, SW_SHOW);
    SetForegroundWindow(g_window);
    SetFocus(g_window);
    if (!g_caret) {
        CreateCaret(g_window, nullptr, 1, px(18));
        ShowCaret(g_window);
        g_caret = true;
        draw();
    }
    SetTimer(g_window, kSlide, ui::kSlideTick, nullptr);
    look();
    taskbar::changed();
}

void toggle() {
    if (g_shown) return hide();
    open();
}

static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case kFound: {
            g_looking = false;
            std::unique_ptr<std::vector<Program>> fresh(reinterpret_cast<std::vector<Program> *>(lp));
            if (fresh) {
                for (Program &old : g_apps)
                    if (old.icon) DestroyIcon(old.icon);
                g_apps = std::move(*fresh);
                if (g_shown) {
                    rebuild();
                    draw();
                }
            }
            return 0;
        }
        case kFilesFound: {
            g_looking_files = false;
            std::unique_ptr<std::vector<LocalFile>> fresh(reinterpret_cast<std::vector<LocalFile> *>(lp));
            if (fresh) {
                for (LocalFile &old : g_files)
                    if (old.icon) DestroyIcon(old.icon);
                g_files = std::move(*fresh);
                if (g_shown) {
                    rebuild();
                    draw();
                }
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == kSlide) {
                if (GetTickCount64() - g_opened >= ui::kSlideTime) KillTimer(w, kSlide);
                place();
            } else if (wp == kTipTimer) {
                show_scheduled_tip();
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_shown && !g_in_menu) hide();
            return 0;
        case WM_CHAR:
            if (wp == VK_BACK) {
                if (!g_query.empty()) {
                    g_query.pop_back();
                    g_scroll = 0;
                    g_selected = 0;
                    rebuild();
                    draw();
                }
            } else if (wp >= 32) {
                g_query.push_back(static_cast<wchar_t>(wp));
                g_scroll = 0;
                g_selected = 0;
                rebuild();
                draw();
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                if (!g_query.empty()) {
                    g_query.clear();
                    g_tab = Tab::All;
                    g_scroll = 0;
                    g_selected = 0;
                    rebuild();
                    draw();
                } else {
                    hide();
                }
            } else if (wp == VK_RETURN) {
                if (g_selected >= 0 && g_selected < static_cast<int>(g_results.size())) launch_result(g_results[g_selected]);
            } else if (wp == VK_DOWN && !g_results.empty()) {
                g_selected = (g_selected + 1) % static_cast<int>(g_results.size());
                ensure_visible(g_selected);
                build_preview_actions();
                draw();
            } else if (wp == VK_UP && !g_results.empty()) {
                g_selected = (g_selected - 1 + static_cast<int>(g_results.size())) % static_cast<int>(g_results.size());
                ensure_visible(g_selected);
                build_preview_actions();
                draw();
            } else if (wp == VK_RIGHT && !g_autocomplete.empty()) {
                g_query += g_autocomplete;
                g_scroll = 0;
                g_selected = 0;
                rebuild();
                draw();
            } else if (wp == VK_TAB && !g_query.empty()) {
                if (!g_autocomplete.empty()) {
                    g_query += g_autocomplete;
                } else {
                    g_tab = static_cast<Tab>((static_cast<int>(g_tab) + 1) % static_cast<int>(Tab::Count));
                }
                g_scroll = 0;
                g_selected = 0;
                rebuild();
                draw();
            }
            return 0;
        case WM_MOUSEWHEEL: {
            cancel_tip();
            const RECT lpane = left_pane();
            int max_scroll = std::max<int>(0, g_content_h - (lpane.bottom - lpane.top));
            g_scroll = std::clamp(g_scroll - GET_WHEEL_DELTA_WPARAM(wp) * px(44) / WHEEL_DELTA, 0, max_scroll);
            draw();
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g_sb_drag) {
                scroll_from_thumb(p.y - g_sb_grab_y);
                draw();
                return 0;
            }
            if (g_dragging) {
                const RECT lpane = left_pane();
                int max_scroll = std::max<int>(0, g_content_h - (lpane.bottom - lpane.top));
                g_scroll = std::clamp<int>(g_drag_scroll - (p.y - g_drag_y), 0, max_scroll);
                draw();
                return 0;
            }
            const RECT lpane = left_pane();
            const RECT tr = sb_track();
            const bool hsb = g_content_h > (lpane.bottom - lpane.top) && PtInRect(&tr, p);
            int hl = hsb ? -1 : hit_left_result(p);
            int hh = hsb ? -1 : hit_left_header(p);
            int ht = -1, hc = -1, htop = -1, ha = -1;
            const RECT mr = more_rect(), br = back_rect(), cr = clear_rect();
            bool hmore = PtInRect(&mr, p);
            bool hback = !g_query.empty() && PtInRect(&br, p);
            bool hclr = !g_query.empty() && PtInRect(&cr, p);

            if (!g_query.empty()) {
                for (int i = 0; i < static_cast<int>(Tab::Count); ++i)
                    if (g_tab_rects[i].right > g_tab_rects[i].left && PtInRect(&g_tab_rects[i], p)) { ht = i; break; }
                for (int i = 0; i < static_cast<int>(g_actions.size()); ++i)
                    if (PtInRect(&g_actions[i].rect, p)) { ha = i; break; }
            } else {
                for (int i = 0; i < static_cast<int>(g_chips.size()); ++i)
                    if (PtInRect(&g_chips[i].rect, p)) { hc = i; break; }
                for (int i = 0; i < static_cast<int>(g_top_apps.size()); ++i)
                    if (PtInRect(&g_top_apps[i].rect, p)) { htop = i; break; }
            }

            if (hl != g_hover_left || hh != g_hover_hdr || ht != g_hover_tab || hc != g_hover_chip ||
                htop != g_hover_top || ha != g_hover_action || hmore != g_hover_more || hback != g_hover_back ||
                hclr != g_hover_clear || hsb != g_hover_sb) {
                g_hover_left = hl;
                g_hover_hdr = hh;
                g_hover_tab = ht;
                g_hover_chip = hc;
                g_hover_top = htop;
                g_hover_action = ha;
                g_hover_more = hmore;
                g_hover_back = hback;
                g_hover_clear = hclr;
                g_hover_sb = hsb;
                draw();
                schedule_tip();
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            cancel_tip();
            if (g_hover_left != -1 || g_hover_hdr != -1 || g_hover_tab != -1 || g_hover_chip != -1 ||
                g_hover_top != -1 || g_hover_action != -1 || g_hover_more || g_hover_back || g_hover_clear || g_hover_sb) {
                g_hover_left = g_hover_hdr = g_hover_tab = g_hover_chip = g_hover_top = g_hover_action = -1;
                g_hover_more = g_hover_back = g_hover_clear = g_hover_sb = false;
                draw();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            cancel_tip();
            const RECT lpane = left_pane();
            const RECT tr = sb_track();
            if (g_content_h > (lpane.bottom - lpane.top) && PtInRect(&tr, p)) {
                const RECT th = sb_thumb();
                g_sb_drag = true;
                g_hover_sb = true;
                if (p.y >= th.top && p.y <= th.bottom) {
                    g_sb_grab_y = p.y - th.top;
                } else {
                    g_sb_grab_y = (th.bottom - th.top) / 2;
                    scroll_from_thumb(p.y - g_sb_grab_y);
                }
                SetCapture(w);
                draw();
                return 0;
            }
            if (PtInRect(&lpane, p)) {
                g_dragging = true;
                g_drag_y = p.y;
                g_drag_scroll = g_scroll;
                SetCapture(w);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (g_sb_drag) {
                g_sb_drag = false;
                ReleaseCapture();
                draw();
                return 0;
            }
            bool moved = g_dragging && std::abs(p.y - g_drag_y) > px(8);
            if (g_dragging) {
                g_dragging = false;
                ReleaseCapture();
            }
            if (moved) return 0;

            const RECT mr = more_rect();
            if (PtInRect(&mr, p)) {
                more_menu(Canvas::on_screen(w, {mr.right, mr.bottom}));
                return 0;
            }
            if (!g_query.empty()) {
                const RECT cr = clear_rect(), br = back_rect();
                if (PtInRect(&cr, p) || PtInRect(&br, p)) {
                    g_query.clear();
                    g_tab = Tab::All;
                    g_scroll = 0;
                    g_selected = 0;
                    rebuild();
                    draw();
                    return 0;
                }
                for (int i = 0; i < static_cast<int>(Tab::Count); ++i) {
                    if (g_tab_rects[i].right > g_tab_rects[i].left && PtInRect(&g_tab_rects[i], p)) {
                        g_tab = static_cast<Tab>(i);
                        g_scroll = 0;
                        g_selected = 0;
                        rebuild();
                        draw();
                        return 0;
                    }
                }
                for (const PreviewAction &act : g_actions) {
                    if (PtInRect(&act.rect, p)) {
                        run_preview_action(act.id);
                        return 0;
                    }
                }
            } else {
                for (const QuickChip &ch : g_chips) {
                    if (PtInRect(&ch.rect, p) && ch.setting_idx >= 0 && ch.setting_idx < static_cast<int>(ARRAYSIZE(kSettings))) {
                        Result sr{Result::Kind::Setting, ch.setting_idx, ch.label, type_label(Result::Kind::Setting), L"", nullptr, kSettings[ch.setting_idx].glyph, {}, false, false};
                        launch_result(sr);
                        return 0;
                    }
                }
                for (const Result &ta : g_top_apps) {
                    if (PtInRect(&ta.rect, p)) {
                        launch_result(ta);
                        return 0;
                    }
                }
            }
            if (int hi = hit_left_header(p); hi >= 0) {
                g_tab = g_headers[hi].target;
                g_scroll = 0;
                g_selected = 0;
                rebuild();
                draw();
                return 0;
            }
            if (int idx = hit_left_result(p); idx >= 0) {
                const RECT lpane = left_pane();
                const int rel_x = p.x - lpane.left;
                const RECT &rr = g_results[idx].rect;
                // Clicking the right chevron strip selects the item into the right Preview Card without launching.
                if (!g_query.empty() && two_pane() && idx != g_selected && rel_x >= rr.right - px(32)) {
                    g_selected = idx;
                    build_preview_actions();
                    draw();
                } else {
                    launch_result(g_results[idx]);
                }
            }
            return 0;
        }
        case WM_RBUTTONUP: {
            const POINT scr = Canvas::on_screen(w, p);
            if (int idx = hit_left_result(p); idx >= 0) {
                g_selected = idx;
                build_preview_actions();
                draw();
                context_menu(g_results[idx], scr);
                return 0;
            }
            if (g_query.empty()) {
                for (const Result &ta : g_top_apps) {
                    if (PtInRect(&ta.rect, p)) {
                        context_menu(ta, scr);
                        return 0;
                    }
                }
                for (const QuickChip &ch : g_chips) {
                    if (PtInRect(&ch.rect, p) && ch.setting_idx >= 0 && ch.setting_idx < static_cast<int>(ARRAYSIZE(kSettings))) {
                        Result sr{Result::Kind::Setting, ch.setting_idx, ch.label, type_label(Result::Kind::Setting), L"", nullptr, kSettings[ch.setting_idx].glyph, {}, false, false};
                        context_menu(sr, scr);
                        return 0;
                    }
                }
            }
            more_menu(scr);
            return 0;
        }
        case WM_CLOSE: hide(); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

void init() {
    g_window = ui::popup(L"PntSearch", proc);
    g_fmenu = ui::popup(L"PntSearchMenu", fmenu_proc);
    g_start_pins = programs::pins();
    load_recent();
    look();
}

}  // namespace search
