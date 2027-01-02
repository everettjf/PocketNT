#include "start.hpp"

#include "programs.hpp"
#include "taskbar.hpp"
#include "texts.hpp"

#include <objbase.h>

#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <memory>
#include <string>
#include <vector>

using programs::Program;
using ui::px;

namespace start {

static constexpr UINT kFound = WM_APP;  // lParam: the programs
static constexpr UINT kBack = WM_APP + 1;  // to the front again
static ULONGLONG g_begun;
static constexpr UINT_PTR kSlide = 1, kGlide = 2, kTipTimer = 3;
static int g_tip_key = 0;

static constexpr wchar_t kGroupsVal[] = L"StartGroups";
static constexpr wchar_t kCatsVal[] = L"StartCategories";
static constexpr wchar_t kViewVal[] = L"StartAllView";
static constexpr wchar_t kShowPinnedVal[] = L"StartShowPinned";
static constexpr wchar_t kShowNewVal[] = L"StartShowNew";
static constexpr wchar_t kShowFoldersVal[] = L"StartShowFolders";
static constexpr wchar_t kCompactVal[] = L"StartCompact";

enum class ViewMode { Grid = 0, List = 1, Category = 2 };
enum class RenameTarget { None = 0, Group = 1, Category = 2 };

struct AppGroup {
    std::wstring name;
    std::vector<std::wstring> paths;
};

struct CustomCat {
    std::wstring key;
    std::wstring name;
};

struct CatAssign {
    std::wstring path;
    std::wstring key;
};

struct CategoryGroup {
    std::wstring key;
    std::wstring name;
    std::vector<int> progs;
};

static HWND g_window;
static bool g_shown, g_looking;
static std::vector<Program> g_all;
static std::vector<bool> g_recent_flags;
static std::vector<std::wstring> g_pins;
static std::vector<AppGroup> g_groups;
static std::vector<CustomCat> g_custom_cats;
static std::vector<CatAssign> g_cat_assigns;
static std::vector<CategoryGroup> g_cats;
static std::wstring g_typed;

static ViewMode g_view_mode = ViewMode::Grid;
static bool g_show_pinned = true;
static bool g_show_new = true;
static bool g_show_folders = true;
static bool g_compact = false;

static bool g_az_jump = false;
static int g_open_group = -1;       // index in g_groups when a pinned folder is expanded
static std::wstring g_open_cat_key; // non-empty when a category card is expanded
static RenameTarget g_rename_target = RenameTarget::None;
static std::wstring g_rename_buf;

static int g_scroll, g_height, g_selected = -1;
static int g_footer_hover = -1;
static bool g_in_menu = false;
static ULONGLONG g_opened;  // when the menu was

// Fluent rounded context menu with Segoe Fluent Icons (replaces bare Win32 HMENU).
struct FluentEntry {
    UINT id = 0;
    wchar_t glyph = 0;
    std::wstring label;
    bool sep = false;
    bool checked = false;
    bool submenu = false;
};

static HWND g_fmenu;
static bool g_fmenu_open = false;
static std::vector<FluentEntry> g_fmenu_items;
static std::vector<RECT> g_fmenu_rects;
static int g_fmenu_hover = -1, g_fmenu_w = 0, g_fmenu_h = 0, g_fmenu_x = 0, g_fmenu_y = 0;
static UINT g_fmenu_result = 0;

static std::wstring strip_mnemonic(const wchar_t *s) {
    std::wstring out;
    if (!s) return out;
    for (size_t i = 0; s[i]; ++i) {
        if (s[i] == L'&') {
            if (s[i + 1] == L'&') { out.push_back(L'&'); ++i; }
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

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
        const wchar_t g = e.checked ? 0xE73E : e.glyph;
        if (g) c.symbol(g, {r.left + px(6), r.top, r.left + px(34), r.bottom}, e.checked ? ui::kAccent : ui::kText, 13);
        const int text_r = e.submenu ? r.right - px(26) : r.right - px(12);
        c.text(e.label.c_str(), {r.left + px(38), r.top, text_r, r.bottom}, ui::kText, ui::font(12));
        if (e.submenu) c.symbol(0xE76C, {r.right - px(24), r.top, r.right - px(6), r.bottom}, ui::kFaint, 10);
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

static UINT show_fluent_menu(std::vector<FluentEntry> items, POINT at, bool align_right = false, bool align_bottom = false) {
    if (!g_fmenu || items.empty() || g_fmenu_open) return 0;
    taskbar::hide_tip();
    Canvas measure(1, 1);
    SelectObject(measure.dc, ui::font(12));
    int max_tw = px(130);
    for (const FluentEntry &e : items) {
        if (e.sep) continue;
        SIZE sz{};
        GetTextExtentPoint32W(measure.dc, e.label.c_str(), static_cast<int>(e.label.size()), &sz);
        max_tw = std::max<int>(max_tw, sz.cx + (e.submenu ? px(24) : 0));
    }
    const int pad = px(5);
    g_fmenu_w = std::min<int>(px(300), max_tw + px(62));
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
    int py = align_bottom ? (at.y - g_fmenu_h) : at.y;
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

static bool g_caret;  // in the search box, once it was touched or something was typed

// A finger or the pointer that is down: dragging scrolls (or drags a pinned app into a group).
static bool g_down, g_dragged, g_sb_drag, g_sb_hover;
static int g_down_x, g_down_y, g_down_scroll, g_down_item = -1, g_sb_grab_y;
static float g_speed, g_glide;  // in pixels a ms; where it is, more exactly than g_scroll
static int g_last_y;
static DWORD g_last_time;

// What is on the screen. The list is kept apart, so that scrolling paints only the rows that come into view.
static std::unique_ptr<Canvas> g_list, g_frame;
static int g_list_at, g_list_selected;  // how far it is scrolled in g_list, and what is marked there
static bool g_list_old = true, g_frame_old = true;

enum class Kind {
    Program,
    Group,
    ViewModeBtn,
    AzBackBtn,
    LetterHeader,
    AzTile,
    SubBack,
    SubRename,
    SubAction,
    CategoryCard,
    CatAppIcon,
};

struct Item {
    RECT r;         // in the scrolled content
    Kind kind = Kind::Program;
    int index = -1; // program index, group index, category index, or az bucket index (0='#', 1..26='A'..'Z')
    bool tile = false;
    bool enabled = true;
    bool in_pinned = false;
    bool is_recent = false;
    wchar_t letter = 0;
};

struct SectionTitle {
    int y = 0;
    int x = 0;
    std::wstring text;
};

static std::vector<Item> g_items;
static std::vector<SectionTitle> g_titles;
static int g_letter_y[27];     // scroll y for '#' and 'A'..'Z' in Grid/List (-1 if none)
static bool g_letter_has[27];

static SIZE g_size;  // of the menu. Only layout() measures it: the screen can change at any time, also in the middle of a drawing
static RECT search_box() { return {px(24), px(18), g_size.cx - px(24), px(54)}; }
static RECT view() { return {px(12), px(64), g_size.cx - px(14), g_size.cy - px(56)}; }
static RECT sb_track() {
    const RECT v = view();
    return {g_size.cx - px(14), v.top, g_size.cx - px(1), v.bottom};
}
static RECT sb_thumb() {
    const RECT v = view();
    const int tall = v.bottom - v.top;
    if (g_height <= tall || tall <= 0) return {};
    const int max_scroll = std::max(1, g_height - tall);
    const int len = std::max(px(28), tall * tall / g_height);
    const int at = v.top + (tall - len) * g_scroll / max_scroll;
    return {g_size.cx - px(12), at, g_size.cx - px(2), at + len};
}

struct FooterBtn {
    int id;  // 0=user, 1=docs, 2=downloads, 3=network, 4=profile, 5=explorer, 6=settings, 7=power
    wchar_t glyph;
    RECT r;
};

static std::vector<FooterBtn> footer_buttons() {
    std::vector<FooterBtn> btns;
    const int top = g_size.cy - px(46), bot = g_size.cy - px(10);
    const int side = px(36), gap = px(4);
    int rx = g_size.cx - px(24);
    auto add_right = [&](int id, wchar_t glyph) {
        btns.push_back({id, glyph, {rx - side, top, rx, bot}});
        rx -= side + gap;
    };
    add_right(7, 0xE7E8);  // Power
    if (g_show_folders) {
        add_right(6, 0xE713);  // Settings
        add_right(5, 0xE8B7);  // File Explorer
        add_right(4, 0xE8D4);  // Personal folder
        add_right(3, 0xE774);  // Network
        add_right(2, 0xE896);  // Downloads
        add_right(1, 0xE8A5);  // Documents
    }
    const int user_right = std::max(px(140), rx - px(12));
    btns.push_back({0, 0xE77B, {px(24), top, std::min<int>(user_right, g_size.cx / 2), bot}});
    return btns;
}

static int footer_at(int x, int y) {
    POINT pt{x, y};
    for (const FooterBtn &b : footer_buttons())
        if (PtInRect(&b.r, pt)) return b.id;
    return -1;
}

static bool same_ci(const std::wstring &a, const std::wstring &b) { return lstrcmpiW(a.c_str(), b.c_str()) == 0; }

static std::wstring to_lower(const std::wstring &s) {
    std::wstring out = s;
    for (wchar_t &c : out) c = static_cast<wchar_t>(towlower(c));
    return out;
}

static bool contains_any(const std::wstring &hay, std::initializer_list<const wchar_t *> words) {
    for (const wchar_t *w : words)
        if (hay.find(w) != std::wstring::npos) return true;
    return false;
}

static int index_of(const std::wstring &path) {
    for (int by = 0; by < 3; by++)
        for (size_t i = 0; i < g_all.size(); i++)
            if (programs::is(g_all[i], path, by)) return static_cast<int>(i);
    return -1;
}

static int letter_bucket(const std::wstring &name) {
    for (wchar_t ch : name) {
        if (iswspace(ch)) continue;
        wchar_t u = static_cast<wchar_t>(towupper(ch));
        if (u >= L'A' && u <= L'Z') return 1 + (u - L'A');
        return 0;  // '#' for digits & non-Latin symbols/scripts
    }
    return 0;
}

static wchar_t bucket_char(int b) { return b == 0 ? L'#' : static_cast<wchar_t>(L'A' + b - 1); }

static DWORD read_pref_dword(const wchar_t *name, DWORD fallback) {
    DWORD val = fallback, size = sizeof val;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, name, RRF_RT_REG_DWORD, nullptr, &val, &size) == ERROR_SUCCESS) return val;
    return fallback;
}

static void save_pref_dword(const wchar_t *name, DWORD val) {
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, name, REG_DWORD, &val, sizeof val);
}

static void load_prefs() {
    DWORD vm = read_pref_dword(kViewVal, 0);
    g_view_mode = (vm == 1) ? ViewMode::List : (vm == 2 ? ViewMode::Category : ViewMode::Grid);
    g_show_pinned = read_pref_dword(kShowPinnedVal, 1) != 0;
    g_show_new = read_pref_dword(kShowNewVal, 1) != 0;
    g_show_folders = read_pref_dword(kShowFoldersVal, 1) != 0;
    g_compact = read_pref_dword(kCompactVal, 0) != 0;
}

static void load_groups() {
    g_groups.clear();
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kGroupsVal, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < 4)
        return;
    std::vector<wchar_t> data(size / 2 + 2);
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kGroupsVal, RRF_RT_REG_MULTI_SZ, nullptr, data.data(), &size) != ERROR_SUCCESS)
        return;
    for (const wchar_t *p = data.data(); *p; p += lstrlenW(p) + 1) {
        if (p[0] == L'G' && p[1] == L'\t') {
            g_groups.push_back({p + 2, {}});
        } else if (p[0] == L'A' && p[1] == L'\t' && !g_groups.empty()) {
            g_groups.back().paths.push_back(p + 2);
        }
    }
    std::erase_if(g_groups, [](const AppGroup &g) { return g.paths.empty(); });
}

static void save_groups() {
    std::erase_if(g_groups, [](const AppGroup &g) { return g.paths.empty(); });
    std::wstring all;
    for (const AppGroup &g : g_groups) {
        all += L"G\t";
        all += g.name.empty() ? text_of(Text::FolderDefault) : g.name;
        all.push_back(L'\0');
        for (const std::wstring &path : g.paths) {
            all += L"A\t";
            all += path;
            all.push_back(L'\0');
        }
    }
    all.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kGroupsVal, REG_MULTI_SZ, all.data(), static_cast<DWORD>(all.size() * sizeof(wchar_t)));
}

static void load_categories() {
    g_custom_cats.clear();
    g_cat_assigns.clear();
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kCatsVal, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < 4)
        return;
    std::vector<wchar_t> data(size / 2 + 2);
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kCatsVal, RRF_RT_REG_MULTI_SZ, nullptr, data.data(), &size) != ERROR_SUCCESS)
        return;
    for (const wchar_t *p = data.data(); *p; p += lstrlenW(p) + 1) {
        std::wstring line = p;
        if (line.size() > 2 && (line[0] == L'C' || line[0] == L'M') && line[1] == L'\t') {
            size_t tab = line.find(L'\t', 2);
            if (tab == std::wstring::npos) continue;
            std::wstring a = line.substr(2, tab - 2), b = line.substr(tab + 1);
            if (a.empty() || b.empty()) continue;
            if (line[0] == L'C') g_custom_cats.push_back({a, b});
            else g_cat_assigns.push_back({a, b});
        }
    }
}

static void save_categories() {
    std::wstring all;
    for (const CustomCat &c : g_custom_cats) {
        if (c.key.empty() || c.name.empty()) continue;
        all += L"C\t" + c.key + L"\t" + c.name;
        all.push_back(L'\0');
    }
    for (const CatAssign &m : g_cat_assigns) {
        if (m.path.empty() || m.key.empty()) continue;
        all += L"M\t" + m.path + L"\t" + m.key;
        all.push_back(L'\0');
    }
    all.push_back(L'\0');
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kCatsVal, REG_MULTI_SZ, all.data(), static_cast<DWORD>(all.size() * sizeof(wchar_t)));
}

struct BuiltinCat {
    const wchar_t *key;
    Text label;
};

static constexpr BuiltinCat kBuiltinCats[] = {
    {L"creativity", Text::CatCreativity},
    {L"developer", Text::CatDeveloper},
    {L"entertainment", Text::CatEntertainment},
    {L"internet", Text::CatInternet},
    {L"productivity", Text::CatProductivity},
    {L"utilities", Text::CatUtilities},
    {L"other", Text::CatOther},
};

static std::wstring category_display_name(const std::wstring &key) {
    for (const CustomCat &c : g_custom_cats)
        if (same_ci(c.key, key) && !c.name.empty()) return c.name;
    for (const BuiltinCat &b : kBuiltinCats)
        if (same_ci(b.key, key)) return text_of(b.label);
    return key;
}

static bool is_builtin_cat(const std::wstring &key) {
    for (const BuiltinCat &b : kBuiltinCats)
        if (same_ci(b.key, key)) return true;
    return false;
}

static std::wstring auto_category_key(const Program &p) {
    const std::wstring hay = to_lower(p.name + L" " + p.also + L" " + p.path + L" " + p.target);
    if (contains_any(hay, {L"visual studio", L"vscode", L"vs code", L"android studio", L"github", L"git ", L"git\\", L"git.",
                           L"powershell", L"terminal", L"command prompt", L"cmd.exe", L"python", L"node", L"jdk", L"java",
                           L"intellij", L"pycharm", L"clion", L"rider", L"goland", L"webstorm", L"cmake", L"docker", L"wsl",
                           L"ghidra", L"x64dbg", L"x32dbg", L"cheat engine", L"windbg", L"antigravity", L"cursor", L"sublime",
                           L"notepad++", L"postman", L"xampp", L"heidisql", L"dbeaver", L"jadx", L"imhex", L"mingw", L"msys",
                           L"cygwin", L"debugger", L"compiler", L"ida ", L"ida64", L"sdk", L"chatgpt", L"claude", L"codex"}))
        return L"developer";
    if (contains_any(hay, {L"photoshop", L"illustrator", L"premiere", L"after effects", L"lightroom", L"adobe", L"mspaint",
                           L"paint", L"gimp", L"krita", L"blender", L"inkscape", L"vlc", L"audacity", L"obs ", L"obs64",
                           L"davinci", L"capcut", L"handbrake", L"ffmpeg", L"media player", L"wmplayer", L"music", L"spotify",
                           L"photos", L"snipping", L"figma", L"canva", L"fl studio", L"ableton", L"sound recorder", L"video",
                           L"audio", L"draw", L"design"}))
        return L"creativity";
    if (contains_any(hay, {L"word", L"excel", L"powerpoint", L"onenote", L"outlook", L"office", L"libreoffice", L"wps",
                           L"notepad", L"wordpad", L"acrobat", L"foxit", L"pdf", L"sumatra", L"notion", L"obsidian",
                           L"calendar", L"sticky notes", L"evernote", L"trello", L"writer", L"impress", L"anki", L"zotero"}))
        return L"productivity";
    if (contains_any(hay, {L"steam", L"epic games", L"xbox", L"riot", L"genshin", L"honkai", L"minecraft", L"roblox",
                           L"ubisoft", L"ea app", L"battle.net", L"gog ", L"retroarch", L"dolphin", L"pcsx2", L"rpcs3",
                           L"ppsspp", L"yuzu", L"ryujinx", L"mumu", L"bluestacks", L"ldplayer", L"emulator", L"lossless scaling",
                           L"twitch", L"game"}))
        return L"entertainment";
    if (contains_any(hay, {L"edge", L"msedge", L"chrome", L"firefox", L"brave", L"opera", L"vivaldi", L"browser", L"telegram",
                           L"zalo", L"discord", L"whatsapp", L"messenger", L"skype", L"zoom", L"teams", L"slack", L"thunderbird",
                           L"filezilla", L"winscp", L"putty", L"qbittorrent", L"utorrent", L"transmission", L"idm", L"rustdesk",
                           L"anydesk", L"teamviewer", L"parsec", L"moonlight", L"wireguard", L"tailscale", L"openvpn", L"clash",
                           L"v2ray", L"vpn", L"mail", L"internet"}))
        return L"internet";
    if (contains_any(hay, {L"7-zip", L"7zip", L"winrar", L"peazip", L"nanazip", L"explorer", L"calculator", L"calc.exe",
                           L"clock", L"task manager", L"taskmgr", L"control panel", L"registry", L"regedit", L"disk",
                           L"device manager", L"event viewer", L"services", L"msinfo", L"winver", L"cpu-z", L"cpuz", L"gpu-z",
                           L"hwmonitor", L"hwinfo", L"crystaldisk", L"everything", L"powertoys", L"rufus", L"ventoy", L"process",
                           L"resource", L"performance", L"monitor", L"clean", L"defrag", L"backup", L"character map", L"charmap",
                           L"accessibility", L"magnifier", L"narrator", L"keyboard", L"remote desktop", L"mstsc", L"security",
                           L"defender", L"kaspersky", L"antivirus", L"amd", L"nvidia", L"intel", L"driver", L"settings",
                           L"accessories", L"administrative", L"system", L"utility", L"utilities", L"tools"}))
        return L"utilities";
    return L"other";
}

static std::wstring category_of_program(int prog) {
    if (prog < 0 || prog >= static_cast<int>(g_all.size())) return L"other";
    for (const CatAssign &m : g_cat_assigns)
        if (index_of(m.path) == prog) return m.key;
    return auto_category_key(g_all[prog]);
}

static bool has_custom_assign(int prog) {
    for (const CatAssign &m : g_cat_assigns)
        if (index_of(m.path) == prog) return true;
    return false;
}

static void set_program_category(int prog, const std::wstring &key) {
    if (prog < 0 || prog >= static_cast<int>(g_all.size())) return;
    std::erase_if(g_cat_assigns, [&](const CatAssign &m) { return index_of(m.path) == prog; });
    if (!key.empty()) g_cat_assigns.push_back({g_all[prog].path, key});
    save_categories();
}

static void set_category_name(const std::wstring &key, const std::wstring &name) {
    for (CustomCat &c : g_custom_cats) {
        if (same_ci(c.key, key)) {
            c.name = name;
            save_categories();
            return;
        }
    }
    g_custom_cats.push_back({key, name});
    save_categories();
}

static std::wstring make_custom_category(const std::wstring &base_name) {
    wchar_t key[48];
    wsprintfW(key, L"custom_%llu", static_cast<unsigned long long>(GetTickCount64()));
    g_custom_cats.push_back({key, base_name});
    save_categories();
    return key;
}

static std::vector<std::pair<std::wstring, std::wstring>> all_category_choices() {
    std::vector<std::pair<std::wstring, std::wstring>> out;
    for (const BuiltinCat &b : kBuiltinCats) out.push_back({b.key, category_display_name(b.key)});
    for (const CustomCat &c : g_custom_cats) {
        if (!is_builtin_cat(c.key)) out.push_back({c.key, c.name});
    }
    return out;
}

static void rebuild_categories() {
    g_cats.clear();
    auto find_or_add = [&](const std::wstring &key) -> CategoryGroup & {
        for (CategoryGroup &cg : g_cats)
            if (same_ci(cg.key, key)) return cg;
        g_cats.push_back({key, category_display_name(key), {}});
        return g_cats.back();
    };
    for (size_t i = 0; i < g_all.size(); ++i) {
        std::wstring key = category_of_program(static_cast<int>(i));
        find_or_add(key).progs.push_back(static_cast<int>(i));
    }
    // Keep any currently open custom category visible even if empty.
    if (!g_open_cat_key.empty()) find_or_add(g_open_cat_key);

    for (CategoryGroup &cg : g_cats) {
        std::sort(cg.progs.begin(), cg.progs.end(), [](int a, int b) {
            return lstrcmpiW(g_all[a].name.c_str(), g_all[b].name.c_str()) < 0;
        });
    }
    std::sort(g_cats.begin(), g_cats.end(), [](const CategoryGroup &a, const CategoryGroup &b) {
        const bool ao = same_ci(a.key, L"other"), bo = same_ci(b.key, L"other");
        if (ao != bo) return !ao;
        return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
    });
}

static int find_cat_index(const std::wstring &key) {
    for (size_t i = 0; i < g_cats.size(); ++i)
        if (same_ci(g_cats[i].key, key)) return static_cast<int>(i);
    return -1;
}

static int group_of_program(int prog) {
    for (size_t gi = 0; gi < g_groups.size(); ++gi)
        for (const std::wstring &p : g_groups[gi].paths)
            if (index_of(p) == prog) return static_cast<int>(gi);
    return -1;
}

static void remove_from_groups(int prog) {
    for (AppGroup &g : g_groups)
        std::erase_if(g.paths, [&](const std::wstring &p) { return index_of(p) == prog; });
    if (g_open_group >= 0 && (g_open_group >= static_cast<int>(g_groups.size()) || g_groups[g_open_group].paths.empty())) {
        g_open_group = -1;
        if (g_rename_target == RenameTarget::Group) g_rename_target = RenameTarget::None;
    }
    save_groups();
}

static void ensure_pinned(const std::wstring &path, int prog) {
    bool found = std::any_of(g_pins.begin(), g_pins.end(), [&](const std::wstring &q) { return index_of(q) == prog; });
    if (!found) {
        g_pins.push_back(path);
        programs::set_pins(g_pins);
    }
}

static void move_pin_to_front(int prog) {
    auto it = std::find_if(g_pins.begin(), g_pins.end(), [&](const std::wstring &q) { return index_of(q) == prog; });
    if (it != g_pins.end() && it != g_pins.begin()) {
        std::wstring moved = std::move(*it);
        g_pins.erase(it);
        g_pins.insert(g_pins.begin(), std::move(moved));
        programs::set_pins(g_pins);
    }
}

static bool can_move_pin(int prog, int delta) {
    std::vector<int> vis;
    for (size_t i = 0; i < g_pins.size(); ++i) {
        int idx = index_of(g_pins[i]);
        if (idx >= 0 && group_of_program(idx) < 0) vis.push_back(static_cast<int>(i));
    }
    for (size_t k = 0; k < vis.size(); ++k) {
        if (index_of(g_pins[vis[k]]) == prog) {
            int next = static_cast<int>(k) + delta;
            return next >= 0 && next < static_cast<int>(vis.size());
        }
    }
    return false;
}

static void move_pin_by(int prog, int delta) {
    std::vector<int> vis;
    for (size_t i = 0; i < g_pins.size(); ++i) {
        int idx = index_of(g_pins[i]);
        if (idx >= 0 && group_of_program(idx) < 0) vis.push_back(static_cast<int>(i));
    }
    for (size_t k = 0; k < vis.size(); ++k) {
        if (index_of(g_pins[vis[k]]) == prog) {
            int next = static_cast<int>(k) + delta;
            if (next >= 0 && next < static_cast<int>(vis.size())) {
                std::swap(g_pins[vis[k]], g_pins[vis[next]]);
                programs::set_pins(g_pins);
            }
            return;
        }
    }
}

static std::wstring footer_tip_text(int id) {
    switch (id) {
        case 0: {
            wchar_t user[64] = L"";
            GetEnvironmentVariableW(L"USERNAME", user, 64);
            return user;
        }
        case 1: return text_of(Text::Documents);
        case 2: return text_of(Text::Downloads);
        case 3: return text_of(Text::Network);
        case 4: return text_of(Text::PersonalFolder);
        case 5: return ui::word(ui::Word::FileExplorer);
        case 6: return text_of(Text::Settings);
        case 7: return ui::word(ui::Word::Power);
        default: return {};
    }
}

static bool text_truncated(const std::wstring &s, int max_w, int pt) {
    if (s.empty() || max_w <= 0) return false;
    Canvas m(1, 1);
    SelectObject(m.dc, ui::font(pt));
    SIZE sz{};
    GetTextExtentPoint32W(m.dc, s.c_str(), static_cast<int>(s.size()), &sz);
    return sz.cx > max_w;
}

static int compute_tip_key(int footer_id, int item_idx) {
    if (g_in_menu || g_down || g_sb_drag) return 0;
    if (footer_id >= 1 && footer_id <= 7) return 10 + footer_id;  // icon-only footer buttons
    if (item_idx >= 0 && item_idx < static_cast<int>(g_items.size())) {
        const Item &it = g_items[item_idx];
        if (it.kind == Kind::CatAppIcon && it.index >= 0 && it.index < static_cast<int>(g_all.size()))
            return 1000 + item_idx;  // icon-only app inside category card
        if (it.kind == Kind::Program && it.index >= 0 && it.index < static_cast<int>(g_all.size())) {
            int avail = it.tile ? (it.r.right - it.r.left - px(8)) : (it.r.right - it.r.left - px(60));
            if (text_truncated(g_all[it.index].name, avail, it.tile ? 11 : 12)) return 1000 + item_idx;
        } else if (it.kind == Kind::Group && it.index >= 0 && it.index < static_cast<int>(g_groups.size())) {
            if (text_truncated(g_groups[it.index].name, it.r.right - it.r.left - px(8), 12)) return 1000 + item_idx;
        } else if (it.kind == Kind::CategoryCard && it.index >= 0 && it.index < static_cast<int>(g_cats.size())) {
            if (text_truncated(g_cats[it.index].name, it.r.right - it.r.left - px(8), 12)) return 1000 + item_idx;
        }
    }
    return 0;
}

static void cancel_tip() {
    g_tip_key = 0;
    KillTimer(g_window, kTipTimer);
    taskbar::hide_tip();
}

static void schedule_tip(int footer_id, int item_idx) {
    const int key = compute_tip_key(footer_id, item_idx);
    if (key == g_tip_key) return;
    taskbar::hide_tip();
    KillTimer(g_window, kTipTimer);
    g_tip_key = key;
    if (key != 0) SetTimer(g_window, kTipTimer, 1000, nullptr);
}

static void show_scheduled_tip() {
    KillTimer(g_window, kTipTimer);
    if (!g_shown || g_in_menu || g_down || g_sb_drag || g_tip_key == 0) return;
    if (g_tip_key >= 11 && g_tip_key <= 17) {
        const int fid = g_tip_key - 10;
        if (g_footer_hover != fid) return;
        for (const FooterBtn &b : footer_buttons()) {
            if (b.id == fid) {
                std::wstring txt = footer_tip_text(fid);
                if (!txt.empty()) {
                    POINT top_mid = Canvas::on_screen(g_window, {(b.r.left + b.r.right) / 2, b.r.top - px(4)});
                    taskbar::show_tip(txt.c_str(), top_mid.x, top_mid.y);
                }
                return;
            }
        }
        return;
    }
    if (g_tip_key >= 1000) {
        const int idx = g_tip_key - 1000;
        if (g_selected != idx || idx < 0 || idx >= static_cast<int>(g_items.size())) return;
        const Item &it = g_items[idx];
        std::wstring tip;
        if ((it.kind == Kind::Program || it.kind == Kind::CatAppIcon) && it.index >= 0 && it.index < static_cast<int>(g_all.size()))
            tip = g_all[it.index].name;
        else if (it.kind == Kind::Group && it.index >= 0 && it.index < static_cast<int>(g_groups.size()))
            tip = g_groups[it.index].name;
        else if (it.kind == Kind::CategoryCard && it.index >= 0 && it.index < static_cast<int>(g_cats.size()))
            tip = g_cats[it.index].name;
        if (!tip.empty()) {
            const RECT v = view();
            POINT top_mid = Canvas::on_screen(g_window, {v.left + (it.r.left + it.r.right) / 2, v.top + it.r.top - g_scroll - px(4)});
            taskbar::show_tip(tip.c_str(), top_mid.x, top_mid.y);
        }
    }
}

static void open_known_folder(REFKNOWNFOLDERID id, const wchar_t *fallback_sub) {
    PWSTR path = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path)) && path) {
        ui::open(L"explorer.exe", (std::wstring(L"\"") + path + L"\"").c_str());
        CoTaskMemFree(path);
        return;
    }
    wchar_t prof[MAX_PATH] = L"";
    if (GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH)) {
        std::wstring target = prof;
        if (fallback_sub && *fallback_sub) target += std::wstring(L"\\") + fallback_sub;
        ui::open(L"explorer.exe", (L"\"" + target + L"\"").c_str());
    } else {
        ui::open(L"explorer.exe", L"C:\\");
    }
}

static void open_file_location(const Program &p) {
    const std::wstring &loc = !p.target.empty() ? p.target : p.path;
    if (loc.empty()) return;
    ui::open(L"explorer.exe", (L"/select,\"" + loc + L"\"").c_str());
}

static void show_properties(const Program &p) {
    const std::wstring &loc = !p.path.empty() ? p.path : p.target;
    if (loc.empty()) return;
    SHELLEXECUTEINFOW sei{sizeof sei};
    sei.fMask = SEE_MASK_INVOKEIDLIST;
    sei.hwnd = g_window;
    sei.lpVerb = L"properties";
    sei.lpFile = loc.c_str();
    sei.nShow = SW_SHOW;
    ShellExecuteExW(&sei);
}

static std::wstring reg_str_val(HKEY key, const wchar_t *val) {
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

static DWORD reg_dword_val(HKEY key, const wchar_t *val, DWORD def = 0) {
    DWORD out = def, sz = sizeof out, type = 0;
    if (RegQueryValueExW(key, val, nullptr, &type, reinterpret_cast<BYTE *>(&out), &sz) == ERROR_SUCCESS && type == REG_DWORD)
        return out;
    return def;
}

static std::wstring clean_reg_path(std::wstring p) {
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

static std::wstring find_uninstall_command(const Program &p) {
    if (!p.place.empty()) return {};
    const std::wstring target = clean_reg_path(!p.target.empty() ? p.target : p.path);
    wchar_t sysdir[MAX_PATH] = L"";
    GetSystemDirectoryW(sysdir, MAX_PATH);
    if (!target.empty() && sysdir[0] && lstrlenW(target.c_str()) >= lstrlenW(sysdir) &&
        StrCmpNIW(target.c_str(), sysdir, lstrlenW(sysdir)) == 0) {
        return {};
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
            if (reg_dword_val(sk, L"SystemComponent", 0) != 0 || !reg_str_val(sk, L"ParentKeyName").empty()) {
                RegCloseKey(sk);
                continue;
            }
            std::wstring uninst = reg_str_val(sk, L"UninstallString");
            if (uninst.empty()) {
                RegCloseKey(sk);
                continue;
            }
            std::wstring dname = reg_str_val(sk, L"DisplayName");
            std::wstring dicon = clean_reg_path(reg_str_val(sk, L"DisplayIcon"));
            std::wstring iloc = clean_reg_path(reg_str_val(sk, L"InstallLocation"));
            while (!iloc.empty() && (iloc.back() == L'\\' || iloc.back() == L'/')) iloc.pop_back();
            RegCloseKey(sk);
            bool matched = (!dname.empty() && same_ci(dname, p.name)) ||
                           (!target.empty() && !dicon.empty() && same_ci(dicon, target)) ||
                           (!target_dir.empty() && !iloc.empty() && iloc.size() >= 6 &&
                            target_dir.size() >= iloc.size() &&
                            StrCmpNIW(target_dir.c_str(), iloc.c_str(), static_cast<int>(iloc.size())) == 0 &&
                            (target_dir.size() == iloc.size() || target_dir[iloc.size()] == L'\\'));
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

static std::wstring view_mode_label(ViewMode m) {
    switch (m) {
        case ViewMode::Category: return text_of(Text::ViewCategory);
        case ViewMode::List: return text_of(Text::ViewList);
        default: return text_of(Text::ViewGrid);
    }
}

// Where what was typed is in the name; -1: nowhere. Android's keyboards put a space after a word that was chosen: it does not count.
static int found_at(const std::wstring &name) {
    std::wstring what = g_typed;
    while (!what.empty() && iswspace(what.back())) what.pop_back();
    if (what.empty()) return 0;
    for (const wchar_t *locale : {static_cast<const wchar_t *>(LOCALE_NAME_USER_DEFAULT), static_cast<const wchar_t *>(LOCALE_NAME_INVARIANT)}) {
        SetLastError(0);
        const int at = FindNLSStringEx(locale, FIND_FROMSTART | LINGUISTIC_IGNORECASE, name.c_str(), -1, what.c_str(), -1, nullptr, nullptr, nullptr, 0);
        if (at >= 0 || !GetLastError()) return at;
    }
    return -1;
}

static void refresh_recent_flags() {
    g_recent_flags.assign(g_all.size(), false);
    for (int idx : programs::recent(g_all))
        if (idx >= 0 && idx < static_cast<int>(g_recent_flags.size())) g_recent_flags[idx] = true;
}

static void layout() {
    const RECT work = ui::work_area();
    const int gap = px(12);
    g_size = {std::min<int>(px(620), work.right - work.left - 2 * gap), std::min<int>(px(660), work.bottom - work.top - 2 * gap)};
    g_items.clear();
    g_titles.clear();
    g_list_old = true;
    for (int i = 0; i < 27; ++i) g_letter_y[i] = -1, g_letter_has[i] = false;

    RECT v = view();
    int width = v.right - v.left, y = 0;
    const int margin = px(14);
    const int tile_min_w = g_compact ? px(78) : px(90);
    const int columns = std::max(3, (width - 2 * margin) / tile_min_w);
    const int cell = (width - 2 * margin) / columns;
    const int tile_h = g_compact ? px(78) : px(86);

    for (size_t i = 0; i < g_all.size(); ++i) g_letter_has[letter_bucket(g_all[i].name)] = true;
    rebuild_categories();

    if (!g_typed.empty()) {
        // Instant search results from any view.
        std::vector<std::pair<int, int>> found;
        for (size_t i = 0; i < g_all.size(); i++) {
            int in_name = found_at(g_all[i].name), in_also = found_at(g_all[i].also);
            if (in_name >= 0) found.push_back({in_name, static_cast<int>(i)});
            else if (in_also >= 0) found.push_back({1000 + in_also, static_cast<int>(i)});
        }
        std::sort(found.begin(), found.end());
        const int row_h = g_compact ? px(38) : px(44);
        for (auto &[rank, i] : found) {
            bool rec = i < static_cast<int>(g_recent_flags.size()) && g_recent_flags[i];
            g_items.push_back({{px(8), y, width - px(8), y + row_h}, Kind::Program, i, false, true, false, rec, 0});
            y += row_h;
        }
    } else if (g_az_jump) {
        // A-Z Quick Jump Grid ('#' + 'A'..'Z').
        g_items.push_back({{margin, y + px(4), margin + px(88), y + px(32)}, Kind::AzBackBtn, 0, false, true, false, false, 0});
        g_titles.push_back({y + px(2), margin + px(100), text_of(Text::JumpToLetter)});
        y += px(46);
        const int az_cols = 5, cgap = px(8);
        const int cw = (width - 2 * margin - (az_cols - 1) * cgap) / az_cols;
        const int ch = px(48);
        for (int b = 0; b < 27; ++b) {
            int col = b % az_cols, row = b / az_cols;
            int x0 = margin + col * (cw + cgap), y0 = y + row * (ch + cgap);
            g_items.push_back({{x0, y0, x0 + cw, y0 + ch}, Kind::AzTile, b, false, g_letter_has[b], false, false, bucket_char(b)});
        }
        y += ((27 + az_cols - 1) / az_cols) * (ch + cgap) + px(12);
    } else if (g_open_group >= 0 && g_open_group < static_cast<int>(g_groups.size())) {
        // Expanded Pinned App Group (Folder).
        g_items.push_back({{margin, y + px(4), margin + px(86), y + px(32)}, Kind::SubBack, 0, false, true, false, false, 0});
        g_items.push_back({{margin + px(96), y + px(2), width - margin - px(104), y + px(34)}, Kind::SubRename, g_open_group, false, true, false, false, 0});
        g_items.push_back({{width - margin - px(96), y + px(4), width - margin, y + px(32)}, Kind::SubAction, 0, false, true, false, false, 0});
        y += px(46);

        int n = 0;
        std::vector<int> seen;
        for (const std::wstring &path : g_groups[g_open_group].paths) {
            int i = index_of(path);
            if (i < 0 || std::find(seen.begin(), seen.end(), i) != seen.end()) continue;
            seen.push_back(i);
            bool rec = i < static_cast<int>(g_recent_flags.size()) && g_recent_flags[i];
            int x = margin + n % columns * cell, top = y + n / columns * tile_h;
            g_items.push_back({{x, top, x + cell, top + tile_h}, Kind::Program, i, true, true, true, rec, 0});
            n++;
        }
        y += ((n + columns - 1) / columns) * tile_h + px(12);
    } else if (!g_open_cat_key.empty()) {
        // Expanded Category View.
        int ci = find_cat_index(g_open_cat_key);
        if (ci < 0) {
            g_open_cat_key.clear();
        } else {
            g_items.push_back({{margin, y + px(4), margin + px(86), y + px(32)}, Kind::SubBack, 1, false, true, false, false, 0});
            g_items.push_back({{margin + px(96), y + px(2), width - margin - px(12), y + px(34)}, Kind::SubRename, ci, false, true, false, false, 0});
            y += px(46);

            int n = 0;
            for (int prog : g_cats[ci].progs) {
                bool rec = prog < static_cast<int>(g_recent_flags.size()) && g_recent_flags[prog];
                int x = margin + n % columns * cell, top = y + n / columns * tile_h;
                g_items.push_back({{x, top, x + cell, top + tile_h}, Kind::Program, prog, true, true, false, rec, 0});
                n++;
            }
            y += ((n + columns - 1) / columns) * tile_h + px(12);
        }
    }

    // Main single-scroll Windows 11 Start Menu: Pinned first, then All (Category / Grid / List).
    if (g_typed.empty() && !g_az_jump && g_open_group < 0 && g_open_cat_key.empty()) {
        if (g_show_pinned) {
            g_titles.push_back({y + px(2), margin + px(8), ui::word(ui::Word::Pinned)});
            y += px(38);

            int n = 0;
            std::vector<int> seen;
            for (size_t gi = 0; gi < g_groups.size(); ++gi) {
                bool any = false;
                for (const std::wstring &p : g_groups[gi].paths) {
                    int idx = index_of(p);
                    if (idx >= 0) {
                        any = true;
                        if (std::find(seen.begin(), seen.end(), idx) == seen.end()) seen.push_back(idx);
                    }
                }
                if (!any) continue;
                int x = margin + n % columns * cell, top = y + n / columns * tile_h;
                g_items.push_back({{x, top, x + cell, top + tile_h}, Kind::Group, static_cast<int>(gi), true, true, true, false, 0});
                n++;
            }
            for (const std::wstring &path : g_pins) {
                int i = index_of(path);
                if (i < 0 || std::find(seen.begin(), seen.end(), i) != seen.end()) continue;
                seen.push_back(i);
                int x = margin + n % columns * cell, top = y + n / columns * tile_h;
                g_items.push_back({{x, top, x + cell, top + tile_h}, Kind::Program, i, true, true, true, false, 0});
                n++;
            }
            if (n > 0) y += ((n + columns - 1) / columns) * tile_h + px(16);
            else y += px(8);
        }

        // Section 2: "All" header on left + "View: <Mode> v" selector on right.
        g_titles.push_back({y + px(2), margin + px(8), text_of(Text::All)});
        const int btn_w = px(152);
        g_items.push_back({{width - margin - btn_w, y + px(2), width - margin, y + px(32)}, Kind::ViewModeBtn, 0, false, true, false, false, 0});
        y += px(42);

        if (g_view_mode == ViewMode::Category) {
            const int cat_cols = width - 2 * margin >= px(440) ? 3 : 2;
            const int cgap = px(14);
            const int cw = (width - 2 * margin - (cat_cols - 1) * cgap) / cat_cols;
            const int card_h = g_compact ? px(120) : px(138);
            const int label_h = px(28);
            const int row_h = card_h + label_h + px(10);

            int placed = 0;
            for (size_t ci = 0; ci < g_cats.size(); ++ci) {
                const CategoryGroup &cg = g_cats[ci];
                if (cg.progs.empty()) continue;
                int col = placed % cat_cols, row = placed / cat_cols;
                int x0 = margin + col * (cw + cgap);
                int y0 = y + row * row_h;

                // Emit the card itself first so paint draws the card background before icon slot highlights.
                g_items.push_back({{x0, y0, x0 + cw, y0 + card_h + label_h}, Kind::CategoryCard, static_cast<int>(ci), true, true, false, false, 0});

                // Emit direct clickable slots for the first 3 apps (or all 4 when count == 4).
                const int pad = px(10);
                const int slot_w = (cw - 3 * pad) / 2;
                const int slot_h = (card_h - 3 * pad) / 2;
                const int direct_slots = (cg.progs.size() == 4) ? 4 : std::min<int>(3, static_cast<int>(cg.progs.size()));
                for (int s = 0; s < direct_slots; ++s) {
                    int sx = x0 + pad + (s % 2) * (slot_w + pad);
                    int sy = y0 + pad + (s / 2) * (slot_h + pad);
                    int prog = cg.progs[s];
                    bool rec = prog < static_cast<int>(g_recent_flags.size()) && g_recent_flags[prog];
                    g_items.push_back({{sx, sy, sx + slot_w, sy + slot_h}, Kind::CatAppIcon, prog, true, true, false, rec, 0});
                }
                placed++;
            }
            if (placed > 0) y += ((placed + cat_cols - 1) / cat_cols) * row_h + px(8);
        } else {
            // Grid or List view: strictly '#' first, then 'A'..'Z'.
            std::vector<int> buckets[27];
            for (size_t i = 0; i < g_all.size(); ++i) buckets[letter_bucket(g_all[i].name)].push_back(static_cast<int>(i));

            const int list_row_h = g_compact ? px(36) : px(42);
            for (int b = 0; b < 27; ++b) {
                if (buckets[b].empty()) continue;
                g_letter_y[b] = y;
                g_items.push_back({{margin + px(2), y, margin + px(38), y + px(30)}, Kind::LetterHeader, b, false, true, false, false, bucket_char(b)});
                y += px(34);

                if (g_view_mode == ViewMode::Grid) {
                    int n = 0;
                    for (int prog : buckets[b]) {
                        bool rec = prog < static_cast<int>(g_recent_flags.size()) && g_recent_flags[prog];
                        int x = margin + n % columns * cell, top = y + n / columns * tile_h;
                        g_items.push_back({{x, top, x + cell, top + tile_h}, Kind::Program, prog, true, true, false, rec, 0});
                        n++;
                    }
                    y += ((n + columns - 1) / columns) * tile_h + px(10);
                } else {
                    for (int prog : buckets[b]) {
                        bool rec = prog < static_cast<int>(g_recent_flags.size()) && g_recent_flags[prog];
                        g_items.push_back({{margin, y, width - margin, y + list_row_h}, Kind::Program, prog, false, true, false, rec, 0});
                        y += list_row_h;
                    }
                    y += px(8);
                }
            }
        }
    }

    g_height = y;
    int most = std::max(0, g_height - static_cast<int>(v.bottom - v.top));
    g_scroll = std::clamp(g_scroll, 0, most);
    if (g_selected >= static_cast<int>(g_items.size())) g_selected = -1;
}

// A part of the list, in rows of the view.
static void paint(int from, int to) {
    Canvas &c = *g_list;
    if (g_selected >= 0 && g_selected < static_cast<int>(g_items.size())) {
        const int top = g_items[g_selected].r.top - g_scroll, bottom = g_items[g_selected].r.bottom - g_scroll;
        if (top < to && bottom > from) from = std::min(from, top), to = std::max(to, bottom);
    }
    from = std::max(from, 0), to = std::min(to, c.height);
    if (from >= to) return;
    HRGN clip = CreateRectRgn(0, from, c.width, to);
    SelectClipRgn(c.dc, clip);
    DeleteObject(clip);
    c.fill({0, from, c.width, to}, ui::kPanel);

    for (const SectionTitle &st : g_titles) {
        if (st.y - g_scroll >= to || st.y - g_scroll + px(32) <= from) continue;
        c.text(st.text.c_str(), {st.x, st.y - g_scroll, c.width - px(160), st.y - g_scroll + px(32)}, ui::kText, ui::font(13, true));
    }

    for (size_t i = 0; i < g_items.size(); i++) {
        const Item &it = g_items[i];
        RECT r = it.r;
        OffsetRect(&r, 0, -g_scroll);
        if (r.bottom <= from || r.top >= to) continue;
        const bool hot = static_cast<int>(i) == g_selected;

        if (it.kind == Kind::ViewModeBtn) {
            if (hot) c.round(r, px(6), ui::kHover);
            std::wstring lbl = std::wstring(text_of(Text::ViewPrefix)) + view_mode_label(g_view_mode);
            c.text(lbl.c_str(), {r.left + px(8), r.top, r.right - px(24), r.bottom}, ui::kText, ui::font(12), DT_RIGHT);
            c.symbol(0xE70D, {r.right - px(24), r.top, r.right - px(4), r.bottom}, ui::kFaint, 10);
        } else if (it.kind == Kind::AzBackBtn || it.kind == Kind::SubBack || it.kind == Kind::SubAction) {
            c.round(r, px(6), hot ? ui::kHover : ui::kField);
            if (it.kind == Kind::SubAction) {
                c.text(text_of(Text::Ungroup), r, ui::kText, ui::font(11), DT_CENTER);
            } else {
                std::wstring lbl = std::wstring(L"<  ") + text_of(Text::Back);
                c.text(lbl.c_str(), r, ui::kText, ui::font(11), DT_CENTER);
            }
        } else if (it.kind == Kind::SubRename) {
            const bool editing = g_rename_target != RenameTarget::None;
            c.round(r, px(6), editing ? ui::kField : (hot ? ui::kHover : ui::kPanel));
            if (editing) {
                c.round({r.left, r.bottom - px(2), r.right, r.bottom}, px(1), ui::kAccent);
                std::wstring disp = g_rename_buf + L"|";
                c.text(disp.c_str(), {r.left + px(8), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13, true));
            } else {
                const wchar_t *nm = text_of(Text::FolderDefault);
                if (g_open_group >= 0 && g_open_group < static_cast<int>(g_groups.size())) nm = g_groups[g_open_group].name.c_str();
                else if (it.index >= 0 && it.index < static_cast<int>(g_cats.size())) nm = g_cats[it.index].name.c_str();
                c.text(nm, {r.left + px(8), r.top, r.right - px(8), r.bottom}, ui::kText, ui::font(13, true));
            }
        } else if (it.kind == Kind::LetterHeader) {
            if (hot) c.round(r, px(6), ui::kHover);
            wchar_t s[2] = {it.letter, 0};
            c.text(s, r, hot ? ui::kAccent : ui::kText, ui::font(13, true), DT_CENTER);
        } else if (it.kind == Kind::AzTile) {
            c.round(r, px(8), (it.enabled && hot) ? ui::kAccent : (it.enabled ? ui::kField : ui::kPanel));
            wchar_t s[2] = {it.letter, 0};
            COLORREF fg = !it.enabled ? ui::kBorder : (hot ? RGB(255, 255, 255) : ui::kText);
            c.text(s, r, fg, ui::font(16, it.enabled), DT_CENTER);
        } else if (it.kind == Kind::Group) {
            if (hot) c.round({r.left + px(2), r.top + px(2), r.right - px(2), r.bottom - px(2)}, px(6), ui::kHover);
            const AppGroup &g = g_groups[it.index];
            const int fsz = px(44);
            RECT box{(r.left + r.right - fsz) / 2, r.top + px(6), (r.left + r.right + fsz) / 2, r.top + px(6) + fsz};
            c.round(box, px(8), ui::kBorder);
            c.round({box.left + 1, box.top + 1, box.right - 1, box.bottom - 1}, px(7), ui::kField);
            int drawn = 0;
            const int mini = px(15), pad = px(5), step = px(19);
            for (const std::wstring &p : g.paths) {
                int pi = index_of(p);
                if (pi < 0) continue;
                int gx = box.left + pad + (drawn % 2) * step;
                int gy = box.top + pad + (drawn / 2) * step;
                c.icon(g_all[pi].icon, gx, gy, mini);
                if (++drawn >= 4) break;
            }
            c.text(g.name.c_str(), {r.left + px(4), r.top + px(54), r.right - px(4), r.top + px(74)}, ui::kText, ui::font(12), DT_CENTER);
        } else if (it.kind == Kind::CategoryCard) {
            if (it.index < 0 || it.index >= static_cast<int>(g_cats.size())) continue;
            const CategoryGroup &cg = g_cats[it.index];
            const int label_h = px(28);
            RECT card{r.left, r.top, r.right, r.bottom - label_h};
            c.round(card, px(10), hot ? ui::kAccent : ui::kBorder);
            c.round({card.left + 1, card.top + 1, card.right - 1, card.bottom - 1}, px(9), hot ? ui::kHover : ui::kField);

            const int pad = px(10);
            const int slot_w = (card.right - card.left - 3 * pad) / 2;
            const int slot_h = (card.bottom - card.top - 3 * pad) / 2;
            const int big = g_compact ? px(30) : px(34);
            const int count = static_cast<int>(cg.progs.size());
            const int direct_slots = (count == 4) ? 4 : std::min(3, count);

            // Slots 0..2 (and slot 3 if count == 4) draw large app icons.
            for (int s = 0; s < direct_slots; ++s) {
                int sx = card.left + pad + (s % 2) * (slot_w + pad);
                int sy = card.top + pad + (s / 2) * (slot_h + pad);
                c.icon(g_all[cg.progs[s]].icon, sx + (slot_w - big) / 2, sy + (slot_h - big) / 2, big);
            }
            // If more than 4 apps, quadrant 3 draws a crisp 2x2 mini-cluster of the remaining apps.
            if (count > 4) {
                int sx = card.left + pad + (slot_w + pad);
                int sy = card.top + pad + (slot_h + pad);
                const int mini = g_compact ? px(14) : px(16);
                const int mgap = px(3);
                const int block = 2 * mini + mgap;
                const int bx = sx + (slot_w - block) / 2;
                const int by = sy + (slot_h - block) / 2;
                for (int m = 0; m < 4 && 3 + m < count; ++m) {
                    int mx = bx + (m % 2) * (mini + mgap);
                    int my = by + (m / 2) * (mini + mgap);
                    c.icon(g_all[cg.progs[3 + m]].icon, mx, my, mini);
                }
            }
            c.text(cg.name.c_str(), {r.left + px(4), card.bottom + px(4), r.right - px(4), r.bottom}, ui::kText, ui::font(12), DT_CENTER);
        } else if (it.kind == Kind::CatAppIcon) {
            if (!hot || it.index < 0 || it.index >= static_cast<int>(g_all.size())) continue;
            // Subtle hover pill behind the directly clickable app icon inside the Category card.
            c.round(r, px(8), ui::kHover);
            const int big = g_compact ? px(30) : px(34);
            c.icon(g_all[it.index].icon, (r.left + r.right - big) / 2, (r.top + r.bottom - big) / 2, big);
        } else {
            const Program &p = g_all[it.index];
            if (hot) c.round({r.left + px(2), r.top + px(2), r.right - px(2), r.bottom - px(2)}, px(6), ui::kHover);
            if (it.tile) {
                const int side = px(32);
                const int icon_y = r.top + (g_compact ? px(6) : px(10));
                c.icon(p.icon, (r.left + r.right - side) / 2, icon_y, side);
                const int name_y = icon_y + side + px(4);
                c.text(p.name.c_str(), {r.left + px(4), name_y, r.right - px(4), name_y + px(18)}, ui::kText, ui::font(11), DT_CENTER);
                if (g_show_new && it.is_recent && !it.in_pinned) {
                    c.text(text_of(Text::NewBadge), {r.left + px(4), name_y + px(16), r.right - px(4), r.bottom - px(2)}, ui::kAccent, ui::font(10), DT_CENTER);
                }
            } else {
                const int side = px(24);
                c.icon(p.icon, r.left + px(12), (r.top + r.bottom - side) / 2, side);
                const bool show_tag = g_show_new && it.is_recent;
                const int right_pad = show_tag ? px(56) : px(8);
                c.text(p.name.c_str(), {r.left + px(46), r.top, r.right - right_pad, r.bottom}, ui::kText, ui::font(12));
                if (show_tag) {
                    c.text(text_of(Text::NewBadge), {r.right - px(52), r.top, r.right - px(10), r.bottom}, ui::kAccent, ui::font(10, true), DT_RIGHT);
                }
            }
        }
    }

    if (g_items.empty() && !g_typed.empty())
        c.text(ui::word(ui::Word::NoMatch), {0, 0, c.width, px(60)}, ui::kFaint, ui::font(12), DT_CENTER);
    SelectClipRgn(c.dc, nullptr);
}

static void paint_list() {
    const RECT v = view();
    const int wide = v.right - v.left, tall = v.bottom - v.top;
    if (!g_list || g_list->width != wide || g_list->height != tall) g_list = std::make_unique<Canvas>(wide, tall), g_list_old = true;
    const int moved = g_scroll - g_list_at;
    if (g_list_old || abs(moved) >= tall) {
        paint(0, tall);
    } else {
        if (moved) {
            g_list->scroll(moved);
            if (moved > 0) paint(tall - moved, tall);
            else paint(0, -moved);
        }
        if (g_list_selected != g_selected) {
            // If hovering over or leaving a CatAppIcon inside a CategoryCard, repaint the parent card bounds too.
            for (int i : {g_list_selected, g_selected}) {
                if (i >= 0 && i < static_cast<int>(g_items.size())) {
                    int top = g_items[i].r.top - g_scroll, bot = g_items[i].r.bottom - g_scroll;
                    if (g_items[i].kind == Kind::CatAppIcon) {
                        for (int j = i - 1; j >= 0; --j) {
                            if (g_items[j].kind == Kind::CategoryCard) {
                                top = std::min<int>(top, g_items[j].r.top - g_scroll);
                                bot = std::max<int>(bot, g_items[j].r.bottom - g_scroll);
                                break;
                            }
                        }
                    }
                    paint(top, bot);
                }
            }
        }
    }
    g_list_old = false;
    g_list_at = g_scroll;
    g_list_selected = g_selected;
}

// What is around the list.
static void paint_frame() {
    const SIZE s = g_size;
    const RECT v = view();
    if (!g_frame || g_frame->width != s.cx || g_frame->height != s.cy) g_frame = std::make_unique<Canvas>(s.cx, s.cy);
    Canvas &c = *g_frame;
    c.fill({0, 0, s.cx, s.cy}, ui::kPanel);
    c.fill({0, v.bottom, s.cx, s.cy}, ui::kBar);
    c.fill({0, v.bottom, s.cx, v.bottom + 1}, ui::kBorder);

    RECT box = search_box();
    c.round(box, px(17), ui::kBorder);
    c.round({box.left + 1, box.top + 1, box.right - 1, box.bottom - 1}, px(16), ui::kField);
    c.symbol(0xE721, {box.left + px(6), box.top, box.left + px(38), box.bottom}, ui::kFaint, 14);
    RECT text{box.left + px(42), box.top, box.right - px(12), box.bottom};
    c.text(g_typed.empty() ? ui::word(ui::Word::SearchHint) : g_typed.c_str(), text, g_typed.empty() ? ui::kFaint : ui::kText, ui::font(13));
    SIZE typed{};
    SelectObject(c.dc, ui::font(13));
    GetTextExtentPoint32W(c.dc, g_typed.c_str(), static_cast<int>(g_typed.size()), &typed);

    wchar_t user[64] = L"";
    GetEnvironmentVariableW(L"USERNAME", user, 64);
    for (const FooterBtn &b : footer_buttons()) {
        if (b.id == g_footer_hover) c.round(b.r, px(6), ui::kHover);
        if (b.id == 0) {
            RECT av{b.r.left + px(4), b.r.top + px(4), b.r.left + px(32), b.r.top + px(32)};
            c.round(av, px(14), ui::kActive);
            c.symbol(b.glyph, av, ui::kText, 14);
            c.text(user, {av.right + px(10), b.r.top, b.r.right - px(6), b.r.bottom}, ui::kText, ui::font(12));
        } else {
            c.symbol(b.glyph, b.r, ui::kText, 15);
        }
    }

    c.panel(px(8), ui::kBorder);
    const int at = std::min<int>(text.left + typed.cx, text.right);
    SetCaretPos(Canvas::from_right ? s.cx - 1 - at : at, box.top + px(9));
    g_frame_old = false;
}

// Where the menu is while it slides in.
static void place() {
    if (!g_shown || !g_frame) return;
    const RECT work = ui::work_area();
    const int side = (Canvas::from_right ? GetSystemMetrics(SM_CXSCREEN) - work.right : work.left) + px(12);
    const int x = taskbar::in_the_middle() ? std::max<int>(side, (work.left + work.right - g_frame->width) / 2) : side;
    ui::slide_panel(*g_frame, g_window, x, taskbar::start_on_bar() ? work.bottom + px(12) : work.bottom, g_opened);
}

static void draw() {
    if (!g_shown) return;
    const SIZE s = g_size;
    if (g_frame_old || !g_frame || g_frame->width != s.cx || g_frame->height != s.cy) paint_frame();
    paint_list();
    const RECT v = view();
    Canvas &c = *g_frame;
    c.insert(*g_list, v.left, v.top);
    const RECT edge{v.right, v.top, s.cx - 1, v.bottom};
    c.fill(edge, ui::kPanel);
    const int tall = v.bottom - v.top;
    if (g_height > tall) {
        const RECT th = sb_thumb();
        const bool active = g_sb_drag || g_sb_hover;
        if (active) c.round({s.cx - px(10), v.top, s.cx - px(3), v.bottom}, px(3), ui::kField, 180);
        const int x0 = active ? s.cx - px(9) : s.cx - px(7);
        const int x1 = active ? s.cx - px(4) : s.cx - px(4);
        c.round({x0, th.top, x1, th.bottom}, active ? px(3) : px(1), g_sb_drag ? ui::kAccent : ui::kFaint, active ? 230 : 160);
    }
    c.opaque(edge);
    place();
}

static void caret(bool on) {
    if (on == g_caret) return;
    g_caret = on;
    if (on) {
        CreateCaret(g_window, nullptr, 1, px(18));
        ShowCaret(g_window);
        g_frame_old = true;
        draw();
    } else {
        DestroyCaret();
    }
}

static void look() {
    if (g_looking) return;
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

static POINT g_pointer;

static bool tapped_beside() {
    POINT at;
    RECT r;
    LASTINPUTINFO last{sizeof last};
    GetCursorPos(&at);
    GetWindowRect(g_window, &r);
    GetLastInputInfo(&last);
    return !PtInRect(&r, at) && (at.x != g_pointer.x || at.y != g_pointer.y) && GetTickCount() - last.dwTime < 1000;
}

void hide() {
    if (!g_shown) return;
    close_fmenu();
    cancel_tip();
    g_shown = false;
    g_down = false;
    g_sb_drag = false;
    g_sb_hover = false;
    g_rename_target = RenameTarget::None;
    g_footer_hover = -1;
    KillTimer(g_window, kSlide);
    KillTimer(g_window, kGlide);
    ShowWindow(g_window, SW_HIDE);
    Canvas(1, 1).show(g_window, 0, 0);
    g_list.reset();
    g_frame.reset();
}

static void show() {
    g_shown = true;
    g_typed.clear();
    g_az_jump = false;
    g_open_group = -1;
    g_open_cat_key.clear();
    g_rename_target = RenameTarget::None;
    g_scroll = 0;
    g_selected = -1;
    g_footer_hover = -1;
    g_opened = GetTickCount64();
    GetCursorPos(&g_pointer);
    g_frame_old = true;
    layout();
    draw();
    ShowWindow(g_window, SW_SHOW);
    SetForegroundWindow(g_window);
    SetFocus(g_window);
    SetTimer(g_window, kSlide, ui::kSlideTick, nullptr);
    look();
}

static void commit_rename() {
    if (g_rename_target == RenameTarget::None) return;
    const RenameTarget target = g_rename_target;
    g_rename_target = RenameTarget::None;
    std::wstring trimmed = g_rename_buf;
    while (!trimmed.empty() && iswspace(trimmed.back())) trimmed.pop_back();
    if (!trimmed.empty()) {
        if (target == RenameTarget::Group && g_open_group >= 0 && g_open_group < static_cast<int>(g_groups.size())) {
            g_groups[g_open_group].name = trimmed;
            save_groups();
        } else if (target == RenameTarget::Category && !g_open_cat_key.empty()) {
            set_category_name(g_open_cat_key, trimmed);
        }
    }
    layout();
    draw();
}

static void set_view_mode(ViewMode m) {
    if (g_view_mode == m && !g_az_jump && g_open_group < 0 && g_open_cat_key.empty()) return;
    g_view_mode = m;
    save_pref_dword(kViewVal, static_cast<DWORD>(m));
    g_az_jump = false;
    g_open_group = -1;
    g_open_cat_key.clear();
    g_rename_target = RenameTarget::None;
    g_selected = -1;
    layout();
    draw();
}

static void jump_to_bucket(int bucket) {
    g_az_jump = false;
    g_open_group = -1;
    g_open_cat_key.clear();
    g_rename_target = RenameTarget::None;
    if (g_view_mode == ViewMode::Category) {
        g_view_mode = ViewMode::Grid;
        save_pref_dword(kViewVal, static_cast<DWORD>(g_view_mode));
    }
    g_scroll = 0;
    g_selected = -1;
    layout();
    if (bucket >= 0 && bucket < 27 && g_letter_y[bucket] >= 0) {
        const RECT v = view();
        g_scroll = std::clamp(g_letter_y[bucket], 0, std::max(0, g_height - static_cast<int>(v.bottom - v.top)));
    }
    draw();
}

static void show_view_mode_menu(POINT at) {
    std::vector<FluentEntry> items = {
        {1, 0xF0E2, text_of(Text::ViewCategory), false, g_view_mode == ViewMode::Category, false},
        {2, 0xE80A, text_of(Text::ViewGrid), false, g_view_mode == ViewMode::Grid, false},
        {3, 0xE8FD, text_of(Text::ViewList), false, g_view_mode == ViewMode::List, false},
    };
    UINT cmd = show_fluent_menu(std::move(items), at, true, false);
    if (cmd == 1) set_view_mode(ViewMode::Category);
    else if (cmd == 2) set_view_mode(ViewMode::Grid);
    else if (cmd == 3) set_view_mode(ViewMode::List);
}

static void activate_footer(int id, POINT at) {
    switch (id) {
        case 0:
        case 4:
            hide();
            open_known_folder(FOLDERID_Profile, L"");
            break;
        case 1:
            hide();
            open_known_folder(FOLDERID_Documents, L"Documents");
            break;
        case 2:
            hide();
            open_known_folder(FOLDERID_Downloads, L"Downloads");
            break;
        case 3:
            hide();
            ui::open(L"control.exe", L"ncpa.cpl");
            break;
        case 5:
            hide();
            ui::open(L"explorer.exe", L"C:\\");
            break;
        case 6:
            hide();
            ui::open(L"ms-settings:personalization");
            break;
        case 7:
            power_menu(g_window, at);
            break;
    }
}

static void activate_item(int item) {
    if (item < 0 && !g_typed.empty()) {
        std::wstring file = g_typed, args;
        bool quoted = file[0] == L'"';
        size_t end = quoted ? file.find(L'"', 1) : file.find(L' ');
        if (end != std::wstring::npos) {
            args = file.substr(end + 1);
            file = file.substr(quoted ? 1 : 0, end - (quoted ? 1 : 0));
        }
        hide();
        ui::open(file.c_str(), args.c_str());
        return;
    }
    if (item < 0 || item >= static_cast<int>(g_items.size())) return;
    const Item it = g_items[item];
    if (!it.enabled) return;
    switch (it.kind) {
        case Kind::Program:
        case Kind::CatAppIcon:
            if (it.index >= 0 && it.index < static_cast<int>(g_all.size())) {
                hide();
                programs::start(g_all[it.index]);
            }
            break;
        case Kind::Group:
            g_open_group = it.index;
            g_open_cat_key.clear();
            g_rename_target = RenameTarget::None;
            g_scroll = 0;
            g_selected = -1;
            layout();
            draw();
            break;
        case Kind::CategoryCard:
            if (it.index >= 0 && it.index < static_cast<int>(g_cats.size())) {
                g_open_cat_key = g_cats[it.index].key;
                g_open_group = -1;
                g_rename_target = RenameTarget::None;
                g_scroll = 0;
                g_selected = -1;
                layout();
                draw();
            }
            break;
        case Kind::ViewModeBtn: {
            const RECT v = view();
            POINT pt{v.left + it.r.right, v.top + it.r.bottom - g_scroll};
            show_view_mode_menu(Canvas::on_screen(g_window, pt));
            break;
        }
        case Kind::LetterHeader:
            g_az_jump = true;
            g_scroll = 0;
            g_selected = -1;
            layout();
            draw();
            break;
        case Kind::AzBackBtn:
            g_az_jump = false;
            g_scroll = 0;
            g_selected = -1;
            layout();
            draw();
            break;
        case Kind::AzTile:
            jump_to_bucket(it.index);
            break;
        case Kind::SubBack:
            commit_rename();
            g_open_group = -1;
            g_open_cat_key.clear();
            g_scroll = 0;
            g_selected = -1;
            layout();
            draw();
            break;
        case Kind::SubRename:
            if (g_open_group >= 0 && g_open_group < static_cast<int>(g_groups.size())) {
                g_rename_target = RenameTarget::Group;
                g_rename_buf = g_groups[g_open_group].name;
                caret(false);
                g_list_old = true;
                draw();
            } else if (!g_open_cat_key.empty()) {
                g_rename_target = RenameTarget::Category;
                g_rename_buf = category_display_name(g_open_cat_key);
                caret(false);
                g_list_old = true;
                draw();
            }
            break;
        case Kind::SubAction:
            if (g_open_group >= 0 && g_open_group < static_cast<int>(g_groups.size())) {
                g_rename_target = RenameTarget::None;
                g_groups.erase(g_groups.begin() + g_open_group);
                save_groups();
                g_open_group = -1;
                g_scroll = 0;
                g_selected = -1;
                layout();
                draw();
            }
            break;
    }
}

static int item_at(int x, int y) {
    RECT v = view();
    POINT p{x, y};
    if (!PtInRect(&v, p)) return -1;
    p.x -= v.left;
    p.y += g_scroll - v.top;
    // Check direct app icon slots inside Category cards first so they take priority over the card box.
    for (size_t i = 0; i < g_items.size(); i++)
        if (g_items[i].kind == Kind::CatAppIcon && PtInRect(&g_items[i].r, p)) return static_cast<int>(i);
    for (size_t i = 0; i < g_items.size(); i++)
        if (g_items[i].kind != Kind::CatAppIcon && PtInRect(&g_items[i].r, p)) return static_cast<int>(i);
    return -1;
}

static void select(int item) {
    if (item == g_selected) return;
    g_selected = item;
    draw();
}

static void scroll_to(int y) {
    const RECT v = view();
    y = std::clamp(y, 0, std::max(0, g_height - static_cast<int>(v.bottom - v.top)));
    if (y == g_scroll) return;
    g_scroll = y;
    draw();
}

static void move(int dx, int dy) {
    if (g_items.empty()) return;
    int best = -1;
    if (g_selected < 0) {
        best = 0;
    } else {
        const RECT &from = g_items[g_selected].r;
        LONG least = 0x7FFFFFFF, fx = (from.left + from.right) / 2, fy = (from.top + from.bottom) / 2;
        for (size_t i = 0; i < g_items.size(); i++) {
            if (!g_items[i].enabled) continue;
            const RECT &r = g_items[i].r;
            LONG x = (r.left + r.right) / 2 - fx, y = (r.top + r.bottom) / 2 - fy;
            if (dx ? (x * dx <= 0 || labs(y) > px(24)) : y * dy <= 0) continue;
            LONG away = labs(x) + labs(y) * 8;
            if (away < least) least = away, best = static_cast<int>(i);
        }
    }
    if (best < 0) return;
    g_selected = best;
    RECT v = view();
    const RECT &r = g_items[best].r;
    if (r.top < g_scroll) g_scroll = r.top - px(36);
    if (r.bottom > g_scroll + v.bottom - v.top) g_scroll = r.bottom - (v.bottom - v.top);
    g_scroll = std::max(g_scroll, 0);
    draw();
}

static void typed_changed() {
    caret(true);
    g_rename_target = RenameTarget::None;
    g_frame_old = true;
    g_scroll = 0;
    layout();
    g_selected = !g_typed.empty() && !g_items.empty() ? 0 : -1;
    draw();
}

static void background_menu(POINT at) {
    std::vector<FluentEntry> items;
    items.push_back({1, 0xF0E2, std::wstring(text_of(Text::ViewPrefix)) + view_mode_label(g_view_mode), false, false, true});
    items.push_back({4, 0xE8CB, text_of(Text::JumpToLetter), false, false, false});
    items.push_back({0, 0, L"", true, false, false});
    items.push_back({10, 0xE718, text_of(Text::ShowPinned), false, g_show_pinned, false});
    items.push_back({11, 0xE734, text_of(Text::ShowNewBadges), false, g_show_new, false});
    items.push_back({12, 0xE8B7, text_of(Text::ShowFooterFolders), false, g_show_folders, false});
    items.push_back({13, 0xE80A, text_of(Text::CompactGrid), false, g_compact, false});
    items.push_back({0, 0, L"", true, false, false});
    items.push_back({20, 0xE8F4, text_of(Text::NewCategory), false, false, false});
    if (!g_custom_cats.empty() || !g_cat_assigns.empty())
        items.push_back({21, 0xE777, text_of(Text::ResetCategories), false, false, false});
    items.push_back({22, 0xE72C, text_of(Text::RefreshApps), false, false, false});

    UINT cmd = show_fluent_menu(std::move(items), at);
    if (cmd == 1) {
        show_view_mode_menu(at);
    } else if (cmd == 4) {
        g_az_jump = true;
        g_scroll = 0;
        g_selected = -1;
        layout();
        draw();
    } else if (cmd == 10) {
        g_show_pinned = !g_show_pinned;
        save_pref_dword(kShowPinnedVal, g_show_pinned ? 1 : 0);
        layout();
        draw();
    } else if (cmd == 11) {
        g_show_new = !g_show_new;
        save_pref_dword(kShowNewVal, g_show_new ? 1 : 0);
        g_list_old = true;
        draw();
    } else if (cmd == 12) {
        g_show_folders = !g_show_folders;
        save_pref_dword(kShowFoldersVal, g_show_folders ? 1 : 0);
        g_frame_old = true;
        draw();
    } else if (cmd == 13) {
        g_compact = !g_compact;
        save_pref_dword(kCompactVal, g_compact ? 1 : 0);
        layout();
        draw();
    } else if (cmd == 20) {
        std::wstring key = make_custom_category(text_of(Text::NewCategory));
        g_view_mode = ViewMode::Category;
        save_pref_dword(kViewVal, static_cast<DWORD>(g_view_mode));
        g_open_cat_key = key;
        g_open_group = -1;
        g_az_jump = false;
        g_rename_target = RenameTarget::Category;
        g_rename_buf = text_of(Text::NewCategory);
        layout();
        draw();
    } else if (cmd == 21) {
        g_custom_cats.clear();
        g_cat_assigns.clear();
        save_categories();
        g_open_cat_key.clear();
        g_rename_target = RenameTarget::None;
        layout();
        draw();
    } else if (cmd == 22) {
        look();
    }
}

static void footer_menu(POINT at) {
    std::vector<FluentEntry> items = {
        {1, 0xE8B7, ui::word(ui::Word::FileExplorer), false, false, false},
        {2, 0xE9D9, ui::word(ui::Word::TaskManager), false, false, false},
        {3, 0xE756, ui::word(ui::Word::Run), false, false, false},
        {0, 0, L"", true, false, false},
        {4, 0xE8D4, text_of(Text::ShowFooterFolders), false, g_show_folders, false},
    };
    UINT cmd = show_fluent_menu(std::move(items), at, false, true);
    if (cmd == 1) { hide(); ui::open(L"explorer.exe", L"C:\\"); }
    else if (cmd == 2) { hide(); ui::open(L"taskmgr.exe"); }
    else if (cmd == 3) { hide(); ui::run_dialog(taskbar::window()); }
    else if (cmd == 4) {
        g_show_folders = !g_show_folders;
        save_pref_dword(kShowFoldersVal, g_show_folders ? 1 : 0);
        g_frame_old = true;
        draw();
    }
}

static void item_menu(int item, POINT at) {
    const Item it = g_items[item];
    if (it.kind == Kind::Group && it.index >= 0 && it.index < static_cast<int>(g_groups.size())) {
        std::vector<FluentEntry> items;
        if (it.index > 0) {
            items.push_back({3, 0xE74A, text_of(Text::MoveToFront), false, false, false});
            items.push_back({5, 0xE72B, text_of(Text::MoveLeft), false, false, false});
        }
        if (it.index + 1 < static_cast<int>(g_groups.size()))
            items.push_back({6, 0xE72A, text_of(Text::MoveRight), false, false, false});
        if (!items.empty()) items.push_back({0, 0, L"", true, false, false});
        items.push_back({1, 0xE8A7, text_of(Text::Open), false, false, false});
        items.push_back({2, 0xE8AC, text_of(Text::RenameGroup), false, false, false});
        items.push_back({0, 0, L"", true, false, false});
        items.push_back({4, 0xE74D, text_of(Text::Ungroup), false, false, false});

        UINT cmd = show_fluent_menu(std::move(items), at);
        if (cmd == 1) {
            activate_item(item);
        } else if (cmd == 2) {
            g_open_group = it.index;
            g_open_cat_key.clear();
            g_rename_target = RenameTarget::Group;
            g_rename_buf = g_groups[it.index].name;
            g_scroll = 0;
            g_selected = -1;
            layout();
            draw();
        } else if (cmd == 3 && it.index > 0) {
            AppGroup moved = std::move(g_groups[it.index]);
            g_groups.erase(g_groups.begin() + it.index);
            g_groups.insert(g_groups.begin(), std::move(moved));
            save_groups();
            layout();
            draw();
        } else if (cmd == 5 && it.index > 0) {
            std::swap(g_groups[it.index], g_groups[it.index - 1]);
            save_groups();
            layout();
            draw();
        } else if (cmd == 6 && it.index + 1 < static_cast<int>(g_groups.size())) {
            std::swap(g_groups[it.index], g_groups[it.index + 1]);
            save_groups();
            layout();
            draw();
        } else if (cmd == 4) {
            g_groups.erase(g_groups.begin() + it.index);
            save_groups();
            layout();
            draw();
        }
        return;
    }

    if (it.kind == Kind::CategoryCard && it.index >= 0 && it.index < static_cast<int>(g_cats.size())) {
        const std::wstring key = g_cats[it.index].key;
        const std::wstring cur_name = g_cats[it.index].name;
        std::vector<FluentEntry> items = {
            {1, 0xE8A7, text_of(Text::Open), false, false, false},
            {2, 0xE8AC, text_of(Text::RenameCategory), false, false, false},
            {3, 0xE8F4, text_of(Text::NewCategory), false, false, false},
        };
        if (!g_custom_cats.empty() || !g_cat_assigns.empty()) {
            items.push_back({0, 0, L"", true, false, false});
            items.push_back({4, 0xE777, text_of(Text::ResetCategories), false, false, false});
        }
        UINT cmd = show_fluent_menu(std::move(items), at);
        if (cmd == 1) {
            activate_item(item);
        } else if (cmd == 2) {
            g_open_cat_key = key;
            g_open_group = -1;
            g_rename_target = RenameTarget::Category;
            g_rename_buf = cur_name;
            g_scroll = 0;
            g_selected = -1;
            layout();
            draw();
        } else if (cmd == 3) {
            std::wstring nk = make_custom_category(text_of(Text::NewCategory));
            g_open_cat_key = nk;
            g_open_group = -1;
            g_rename_target = RenameTarget::Category;
            g_rename_buf = text_of(Text::NewCategory);
            g_scroll = 0;
            g_selected = -1;
            layout();
            draw();
        } else if (cmd == 4) {
            g_custom_cats.clear();
            g_cat_assigns.clear();
            save_categories();
            g_open_cat_key.clear();
            layout();
            draw();
        }
        return;
    }

    if (it.kind == Kind::ViewModeBtn) {
        show_view_mode_menu(at);
        return;
    }
    if (it.kind != Kind::Program && it.kind != Kind::CatAppIcon) {
        background_menu(at);
        return;
    }

    const int program = it.index;
    if (program < 0 || program >= static_cast<int>(g_all.size())) return;
    const programs::Program p = g_all[program];
    auto pinned = std::find_if(g_pins.begin(), g_pins.end(), [&](const std::wstring &q) { return index_of(q) == program; });
    const bool is_pinned = pinned != g_pins.end();
    const int in_group = group_of_program(program);
    const bool has_file = !p.path.empty() && p.place.empty();
    const bool on_bar = has_file && taskbar::is_pinned(p.path, p.target);
    const std::wstring uninst_cmd = find_uninstall_command(p);
    const std::wstring cur_cat = category_of_program(program);
    const auto cat_choices = all_category_choices();

    std::vector<FluentEntry> items;
    if (is_pinned && in_group < 0) {
        if (can_move_pin(program, -1)) {
            items.push_back({11, 0xE74A, text_of(Text::MoveToFront), false, false, false});
            items.push_back({15, 0xE72B, text_of(Text::MoveLeft), false, false, false});
        }
        if (can_move_pin(program, +1)) {
            items.push_back({16, 0xE72A, text_of(Text::MoveRight), false, false, false});
        }
    }
    if (in_group >= 0) {
        items.push_back({5, 0xE8F3, text_of(Text::RemoveFromGroup), false, false, false});
    } else {
        items.push_back({6, 0xE8F4, text_of(Text::NewGroup), false, false, false});
        if (!g_groups.empty()) items.push_back({30, 0xE8B7, text_of(Text::AddToGroup), false, false, true});
    }
    items.push_back({1, is_pinned ? static_cast<wchar_t>(0xE77A) : static_cast<wchar_t>(0xE718),
                     strip_mnemonic(ui::word(is_pinned ? ui::Word::Unpin : ui::Word::Pin)), false, false, false});

    items.push_back({0, 0, L"", true, false, false});
    items.push_back({10, 0xE8A7, text_of(Text::Open), false, false, false});
    if (programs::can_limit(p)) items.push_back({3, 0xE7EF, text_of(Text::NoAdmin), false, false, false});
    if (has_file) items.push_back({12, 0xE8B7, text_of(Text::OpenLocation), false, false, false});

    items.push_back({0, 0, L"", true, false, false});
    if (has_file) items.push_back({4, on_bar ? static_cast<wchar_t>(0xE77A) : static_cast<wchar_t>(0xE840),
                                   text_of(on_bar ? Text::UnpinFromTaskbar : Text::PinToTaskbar), false, false, false});
    items.push_back({31, 0xF0E2, text_of(Text::MoveToCategory), false, false, true});
    items.push_back({2, 0xE8A5, strip_mnemonic(ui::word(ui::Word::ToDesktop)), false, false, false});
    if (has_file) items.push_back({13, 0xE946, text_of(Text::Properties), false, false, false});
    if (!uninst_cmd.empty()) items.push_back({14, 0xE74D, text_of(Text::Uninstall), false, false, false});

    UINT command = show_fluent_menu(std::move(items), at);
    if (command == 30) {
        std::vector<FluentEntry> sub;
        for (size_t gi = 0; gi < g_groups.size() && gi < 32; ++gi)
            sub.push_back({100 + static_cast<UINT>(gi), 0xE8B7, g_groups[gi].name, false, false, false});
        command = show_fluent_menu(std::move(sub), at);
    } else if (command == 31) {
        std::vector<FluentEntry> sub;
        for (size_t ci = 0; ci < cat_choices.size() && ci < 40; ++ci)
            sub.push_back({200 + static_cast<UINT>(ci), 0xF0E2, cat_choices[ci].second, false, same_ci(cat_choices[ci].first, cur_cat), false});
        sub.push_back({0, 0, L"", true, false, false});
        sub.push_back({250, 0xE8F4, text_of(Text::NewCategory), false, false, false});
        if (has_custom_assign(program)) sub.push_back({251, 0xE777, text_of(Text::ResetCategory), false, false, false});
        command = show_fluent_menu(std::move(sub), at);
    }

    if (command == 10) {
        hide();
        programs::start(p);
        return;
    }
    if (command == 11) {
        move_pin_to_front(program);
        layout();
        draw();
        return;
    }
    if (command == 15) {
        move_pin_by(program, -1);
        layout();
        draw();
        return;
    }
    if (command == 16) {
        move_pin_by(program, +1);
        layout();
        draw();
        return;
    }
    if (command == 12) {
        hide();
        open_file_location(p);
        return;
    }
    if (command == 13) {
        show_properties(p);
        return;
    }
    if (command == 14 && !uninst_cmd.empty()) {
        hide();
        run_uninstall_command(uninst_cmd);
        return;
    }
    if (command == 4) {
        taskbar::toggle_pin(p.path, p.name, p.target);
        return;
    }
    if (command == 3) {
        hide();
        programs::start_limited(p);
        return;
    }
    if (command == 2) {
        programs::to_desktop(p);
        return;
    }
    if (command == 5) {
        remove_from_groups(program);
        layout();
        draw();
        return;
    }
    if (command == 6) {
        ensure_pinned(p.path, program);
        remove_from_groups(program);
        AppGroup ng;
        ng.name = text_of(Text::FolderDefault);
        ng.paths.push_back(p.path);
        g_groups.push_back(std::move(ng));
        save_groups();
        g_az_jump = false;
        g_open_cat_key.clear();
        g_open_group = static_cast<int>(g_groups.size()) - 1;
        g_rename_target = RenameTarget::Group;
        g_rename_buf = g_groups[g_open_group].name;
        layout();
        draw();
        return;
    }
    if (command >= 100 && command < 100 + g_groups.size()) {
        size_t gi = command - 100;
        ensure_pinned(p.path, program);
        remove_from_groups(program);
        if (gi < g_groups.size()) {
            g_groups[gi].paths.push_back(p.path);
            save_groups();
        }
        layout();
        draw();
        return;
    }
    if (command >= 200 && command < 200 + cat_choices.size()) {
        set_program_category(program, cat_choices[command - 200].first);
        layout();
        draw();
        return;
    }
    if (command == 250) {
        std::wstring nk = make_custom_category(text_of(Text::NewCategory));
        set_program_category(program, nk);
        g_view_mode = ViewMode::Category;
        save_pref_dword(kViewVal, static_cast<DWORD>(g_view_mode));
        g_open_cat_key = nk;
        g_open_group = -1;
        g_az_jump = false;
        g_rename_target = RenameTarget::Category;
        g_rename_buf = text_of(Text::NewCategory);
        layout();
        draw();
        return;
    }
    if (command == 251) {
        set_program_category(program, L"");
        layout();
        draw();
        return;
    }
    if (command != 1) return;
    if (!is_pinned) {
        g_pins.push_back(p.path);
    } else {
        std::erase_if(g_pins, [&](const std::wstring &q) { return index_of(q) == program; });
        remove_from_groups(program);
    }
    programs::set_pins(g_pins);
    layout();
    draw();
}

void power_menu(HWND owner, POINT at) {
    if (g_fmenu && owner == g_window) {
        std::vector<FluentEntry> items = {
            {1, 0xE7E8, strip_mnemonic(ui::word(ui::Word::ShutDown)), false, false, false},
            {2, 0xE777, strip_mnemonic(ui::word(ui::Word::Restart)), false, false, false},
        };
        UINT command = show_fluent_menu(std::move(items), at, true, true);
        if (!command) return;
        hide();
        CloseHandle(ui::end_session(command == 2));
        return;
    }
    HMENU menu = ui::popup_menu();
    AppendMenuW(menu, MF_STRING, 1, ui::word(ui::Word::ShutDown));
    AppendMenuW(menu, MF_STRING, 2, ui::word(ui::Word::Restart));
    UINT command = TrackPopupMenu(menu, Canvas::menu(TPM_RETURNCMD | TPM_BOTTOMALIGN | TPM_RIGHTALIGN), at.x, at.y, 0, owner, nullptr);
    DestroyMenu(menu);
    if (!command) return;
    hide();
    CloseHandle(ui::end_session(command == 2));
}

static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT pointer = Canvas::pointer(w, lp);
    const int x = pointer.x, y = pointer.y;
    switch (msg) {
        case kFound: {
            auto *all = reinterpret_cast<std::vector<Program> *>(lp);
            std::swap(g_all, *all);
            for (Program &p : *all)
                if (p.icon) DestroyIcon(p.icon);
            delete all;
            g_looking = false;
            refresh_recent_flags();
            layout();
            if (g_selected < 0 && !g_typed.empty() && !g_items.empty()) g_selected = 0;
            draw();
            return 0;
        }
        case WM_TIMER:
            if (wp == kSlide) {
                if (GetTickCount64() - g_opened >= ui::kSlideTime) KillTimer(w, kSlide);
                place();
            } else if (wp == kGlide) {
                const DWORD now = GetTickCount(), past = std::min<DWORD>(now - g_last_time, 50);
                const int before = g_scroll;
                g_last_time = now;
                g_glide += g_speed * past;
                g_speed *= std::pow(0.997f, static_cast<float>(past));
                scroll_to(static_cast<int>(g_glide));
                if (std::fabs(g_speed) < 0.05f || (g_scroll == before && std::fabs(g_glide - g_scroll) >= 1)) KillTimer(w, kGlide);
            } else if (wp == kTipTimer) {
                show_scheduled_tip();
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE) return 0;
            if (g_in_menu) return 0;
            if (g_shown && GetTickCount64() - g_begun < 30000 && reinterpret_cast<HWND>(lp) == taskbar::desktop() && GetAsyncKeyState(VK_LBUTTON) >= 0 && !tapped_beside())
                PostMessageW(w, kBack, 0, 0);
            else hide();
            return 0;
        case kPinned:
            g_pins = programs::pins();
            load_groups();
            load_categories();
            look();
            return 0;
        case kBack:
            if (g_shown) SetForegroundWindow(w), SetFocus(w);
            return 0;
        case WM_KILLFOCUS: caret(false); return 0;
        case WM_LBUTTONDOWN: {
            cancel_tip();
            const RECT v = view();
            const RECT tr = sb_track();
            POINT pt{x, y};
            if (g_height > (v.bottom - v.top) && PtInRect(&tr, pt)) {
                KillTimer(w, kGlide);
                const RECT th = sb_thumb();
                g_sb_drag = true;
                g_sb_hover = true;
                const int tall = v.bottom - v.top;
                const int len = th.bottom - th.top;
                const int span = std::max(1, tall - len);
                if (y >= th.top && y <= th.bottom) {
                    g_sb_grab_y = y - th.top;
                } else {
                    g_sb_grab_y = len / 2;
                    int clamped = std::clamp<int>(y - g_sb_grab_y - v.top, 0, span);
                    scroll_to(clamped * (g_height - tall) / span);
                }
                SetCapture(w);
                draw();
                return 0;
            }
            g_down = true;
            g_dragged = KillTimer(w, kGlide);
            g_speed = 0;
            g_down_x = x;
            g_last_y = y;
            g_last_time = GetMessageTime();
            g_down_y = y;
            g_down_scroll = g_scroll;
            g_down_item = item_at(x, y);
            SetCapture(w);
            select(g_down_item);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g_sb_drag) {
                const RECT v = view();
                const RECT th = sb_thumb();
                const int tall = v.bottom - v.top;
                const int len = th.bottom - th.top;
                const int span = std::max(1, tall - len);
                int clamped = std::clamp<int>(y - g_sb_grab_y - v.top, 0, span);
                scroll_to(clamped * (g_height - tall) / span);
                return 0;
            }
            const RECT v = view();
            const RECT tr = sb_track();
            POINT pt{x, y};
            const bool hsb = !g_down && g_height > (v.bottom - v.top) && PtInRect(&tr, pt);
            if (hsb != g_sb_hover) {
                g_sb_hover = hsb;
                draw();
            }
            const int fh = g_down ? -1 : footer_at(x, y);
            if (fh != g_footer_hover) {
                g_footer_hover = fh;
                g_frame_old = true;
                draw();
            }
            if (g_down && (g_dragged || abs(y - g_down_y) > px(8) || abs(x - g_down_x) > px(8))) {
                g_dragged = true;
                const bool dragging_pin = g_typed.empty() && !g_az_jump && g_open_group < 0 && g_open_cat_key.empty() &&
                                          g_down_item >= 0 && g_down_item < static_cast<int>(g_items.size()) &&
                                          g_items[g_down_item].in_pinned && g_items[g_down_item].kind == Kind::Program;
                if (!dragging_pin || abs(y - g_down_y) >= abs(x - g_down_x)) {
                    if (const DWORD now = GetMessageTime(); now != g_last_time) {
                        g_speed = g_speed * .4f + .6f * static_cast<float>(g_last_y - y) / static_cast<float>(now - g_last_time);
                        g_last_time = now;
                        g_last_y = y;
                    }
                    scroll_to(g_down_scroll + g_down_y - y);
                } else {
                    select(item_at(x, y));
                }
            } else if (!g_down) {
                int hit = hsb ? -1 : item_at(x, y);
                select(hit);
                schedule_tip(fh, hit);
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            cancel_tip();
            if (g_footer_hover != -1 || g_sb_hover) {
                g_footer_hover = -1;
                g_sb_hover = false;
                g_frame_old = true;
                draw();
            }
            return 0;
        case WM_LBUTTONUP: {
            if (g_sb_drag) {
                g_sb_drag = false;
                ReleaseCapture();
                draw();
                return 0;
            }
            bool click = g_down && !g_dragged;
            int src_item = g_down_item;
            g_down = false;
            g_down_item = -1;
            ReleaseCapture();
            // Dragging a pinned app onto another pinned app or folder creates / adds to an app group.
            if (g_dragged && g_typed.empty() && !g_az_jump && g_open_group < 0 && g_open_cat_key.empty() &&
                src_item >= 0 && src_item < static_cast<int>(g_items.size()) &&
                g_items[src_item].in_pinned && g_items[src_item].kind == Kind::Program) {
                int dst_item = item_at(x, y);
                if (dst_item >= 0 && dst_item != src_item && dst_item < static_cast<int>(g_items.size()) && g_items[dst_item].in_pinned) {
                    const Item &src = g_items[src_item];
                    const Item &dst = g_items[dst_item];
                    const std::wstring src_path = g_all[src.index].path;
                    if (dst.kind == Kind::Group && dst.index >= 0 && dst.index < static_cast<int>(g_groups.size())) {
                        ensure_pinned(src_path, src.index);
                        g_groups[dst.index].paths.push_back(src_path);
                        save_groups();
                        layout();
                        draw();
                        return 0;
                    }
                    if (dst.kind == Kind::Program && dst.index != src.index) {
                        const std::wstring dst_path = g_all[dst.index].path;
                        ensure_pinned(src_path, src.index);
                        ensure_pinned(dst_path, dst.index);
                        AppGroup ng;
                        ng.name = text_of(Text::FolderDefault);
                        ng.paths.push_back(dst_path);
                        ng.paths.push_back(src_path);
                        g_groups.push_back(std::move(ng));
                        save_groups();
                        layout();
                        draw();
                        return 0;
                    }
                }
            }
            if (g_dragged && static_cast<DWORD>(GetMessageTime()) - g_last_time < 60 && std::fabs(g_speed) > 0.2f) {
                g_glide = static_cast<float>(g_scroll);
                g_last_time = GetTickCount();
                SetTimer(w, kGlide, 15, nullptr);
            }
            if (!click) return 0;
            RECT search = search_box();
            POINT p{x, y};
            int hit = item_at(x, y);
            if (g_rename_target != RenameTarget::None && (hit < 0 || g_items[hit].kind != Kind::SubRename)) commit_rename();
            caret(PtInRect(&search, p));
            if (int fid = footer_at(x, y); fid >= 0) {
                RECT fr{};
                for (const FooterBtn &b : footer_buttons())
                    if (b.id == fid) fr = b.r;
                activate_footer(fid, Canvas::on_screen(w, {fr.right, fr.top}));
            } else if (hit >= 0) {
                activate_item(hit);
            }
            return 0;
        }
        case WM_RBUTTONUP: {
            const RECT v = view();
            POINT scr = Canvas::on_screen(w, pointer);
            if (y >= v.bottom) {
                footer_menu(scr);
            } else if (int item = item_at(x, y); item >= 0) {
                select(item);
                item_menu(item, scr);
            } else {
                background_menu(scr);
            }
            return 0;
        }
        case WM_MOUSEWHEEL: cancel_tip(); scroll_to(g_scroll - GET_WHEEL_DELTA_WPARAM(wp) * px(60) / WHEEL_DELTA); return 0;
        case WM_KEYDOWN:
            switch (wp) {
                case VK_ESCAPE:
                    if (g_rename_target != RenameTarget::None) {
                        g_rename_target = RenameTarget::None;
                        g_list_old = true;
                        draw();
                    } else if (!g_typed.empty()) {
                        g_typed.clear(), typed_changed();
                    } else if (g_az_jump) {
                        g_az_jump = false;
                        g_scroll = 0;
                        g_selected = -1;
                        layout();
                        draw();
                    } else if (g_open_group >= 0 || !g_open_cat_key.empty()) {
                        g_open_group = -1;
                        g_open_cat_key.clear();
                        g_scroll = 0;
                        g_selected = -1;
                        layout();
                        draw();
                    } else {
                        hide();
                    }
                    return 0;
                case VK_RETURN:
                    if (g_rename_target != RenameTarget::None) commit_rename();
                    else activate_item(g_selected);
                    return 0;
                case VK_LEFT: if (g_rename_target == RenameTarget::None) move(Canvas::from_right ? 1 : -1, 0); return 0;
                case VK_RIGHT: if (g_rename_target == RenameTarget::None) move(Canvas::from_right ? -1 : 1, 0); return 0;
                case VK_UP: if (g_rename_target == RenameTarget::None) move(0, -1); return 0;
                case VK_DOWN: if (g_rename_target == RenameTarget::None) move(0, 1); return 0;
            }
            return 0;
        case WM_CHAR:
            if (g_rename_target != RenameTarget::None) {
                if (wp == VK_BACK) {
                    if (!g_rename_buf.empty()) g_rename_buf.pop_back();
                } else if (wp >= 32 && g_rename_buf.size() < 28) {
                    g_rename_buf += static_cast<wchar_t>(wp);
                } else {
                    return 0;
                }
                g_list_old = true;
                draw();
                return 0;
            }
            if (g_az_jump && g_typed.empty() && wp >= 32) {
                wchar_t u = static_cast<wchar_t>(towupper(static_cast<wchar_t>(wp)));
                int b = (u >= L'A' && u <= L'Z') ? (1 + u - L'A') : (u == L'#' ? 0 : -1);
                if (b >= 0 && g_letter_has[b]) {
                    jump_to_bucket(b);
                    return 0;
                }
            }
            if (wp == VK_BACK) {
                if (!g_typed.empty()) g_typed.pop_back();
            } else if (wp >= 32) {
                g_typed += static_cast<wchar_t>(wp);
            } else {
                return 0;
            }
            typed_changed();
            return 0;
        case WM_CLOSE: hide(); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

void init() {
    g_begun = GetTickCount64();
    g_window = ui::popup(L"PntStart", proc);
    g_fmenu = ui::popup(L"PntStartMenu", fmenu_proc);
    g_pins = programs::pins();
    load_prefs();
    load_groups();
    load_categories();
    look();
}

void toggle() {
    if (g_shown && GetTickCount64() - g_opened < 600) return;
    if (g_shown) hide();
    else show();
}

bool shown() { return g_shown; }

void fit() {
    if (!g_shown) return;
    g_frame_old = true;
    layout();
    draw();
}

}  // namespace start
