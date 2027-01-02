// The taskbar: Start, the task switcher, the app's menu, a button for each window, the notification area, and the
// clock. It also has the shell's keys.
#include "taskbar.hpp"
#include "files.hpp"
#include "programs.hpp"
#include "start.hpp"
#include "status.hpp"
#include "switcher.hpp"
#include "texts.hpp"
#include "tray.hpp"
#include "wallpaper.hpp"

#include <objbase.h>

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <algorithm>
#include <string>
#include <vector>

using ui::px;

namespace taskbar {

static constexpr UINT_PTR kClock = 1, kPreviewHide = 2, kAutoHide = 3, kEdgePoll = 4, kProgressAnim = 5, kAutoSlide = 6, kPreviewSlide = 7, kSettingsSlide = 8, kMenuSlide = 9;

struct Button {
    HWND window;
    bool alert;  // it wants to be looked at
    std::wstring exe;
    ULONG_PTR anchor = 0;
    int progress_state = 0;   // TBPF_NOPROGRESS(0), INDETERMINATE(1), NORMAL(2), ERROR(4), PAUSED(8)
    uint16_t progress_val = 0;  // 0..0xFFFE from explorerframe.dll 0x0440
    bool tb_notified = false;
};
static HWND g_window, g_desktop, g_active, g_tip, g_preview, g_settings, g_sensor, g_menu;
static UINT g_tb_created;
static std::vector<Button> g_buttons;
struct PutAway {
    HWND window;
    bool gone;  // seen minimized since: a program that hangs does it later, or never
};
static std::vector<PutAway> g_put_away;  // by Show desktop, to come back
static HANDLE g_ready;
static UINT g_shell_hook;
static int g_edge;  // left free at both sides

struct PinnedApp {
    std::wstring path;    // .lnk or .exe saved in registry
    std::wstring target;  // resolved .exe target (for matching running windows)
    std::wstring name;    // tooltip / menu label
    HICON icon = nullptr;
};
static std::vector<PinnedApp> g_pinned;
static std::vector<PutAway> g_peeked;  // for as long as the pointer is in the corner
static HWND g_peek_active;

// Taskbar hover thumbnail preview card (Windows 11 style, supports grouped pinned windows).
struct PreviewItem {
    HWND window = nullptr;
    Canvas *pic = nullptr;
};
static std::vector<PreviewItem> g_preview_items;
static bool g_preview_shown, g_preview_over;
static int g_preview_close_hot = -1, g_preview_card_hot = -1;
static int g_preview_anchor_x, g_preview_anchor_y;

// What is where, along the taskbar main axis.
enum class Part { None, Start, Search, Tasks, App, PageUp, PageDown, Overflow, Tray, Emoji, Keyboard, Touchpad, Status, Lang, Clock, Desktop };
struct Place {
    Part part = Part::None;
    int index = 0;
    bool operator==(const Place &o) const { return part == o.part && index == o.index; }
};
static HWND g_bar_drag;
static Place g_hover, g_rdown, g_mdown, g_pressed, g_drag_place;
static POINT g_drag_origin{};
static bool g_dragging_bar = false, g_drag_dirty_pins = false, g_dismissed_popup = false;
static int g_app_page = 0;
static ULONGLONG g_auto_slide_at, g_preview_opened, g_settings_opened;

static RECT bar() {
    RECT r;
    GetClientRect(g_window, &r);
    return r;
}

// Taskbar configuration persisted in Windows' standard registry values.
static constexpr wchar_t kAdvanced[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
static constexpr wchar_t kDevSettings[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\TaskbarDeveloperSettings";
static constexpr wchar_t kSearchKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Search";
static constexpr wchar_t kAlign[] = L"TaskbarAl", kSmall[] = L"TaskbarSmallIcons", kNoPeek[] = L"DisablePreviewDesktop";
static constexpr wchar_t kGlom[] = L"TaskbarGlomLevel", kSearchMode[] = L"SearchboxTaskbarMode";
static constexpr wchar_t kShowTaskView[] = L"ShowTaskViewButton", kEndTaskVal[] = L"TaskbarEndTask";
static constexpr wchar_t kTaskbarPins[] = L"TaskbarPinned", kStartOnBar[] = L"StartMenuOnTaskbar";
static constexpr wchar_t kPosition[] = L"TaskbarPosition", kAutoHideVal[] = L"TaskbarAutoHide";
enum class Combine { Always = 0, WhenFull = 1, Never = 2 };
static bool g_middle, g_small, g_peek_enabled, g_start_on_bar;
static bool g_auto_hide = false, g_show_tasks = true, g_end_task = false;
static bool g_mouse_ui = false;  // compact sizing in mouse mode / desktop; roomier buttons in touch mode
static int g_search_mode = 0;  // 0: hide, 1: icon only, 2: search box
static Side g_side = Side::Bottom;
static Combine g_combine = Combine::WhenFull;
static bool g_auto_revealed = false, g_auto_hiding = false, g_in_menu = false;
static ULONGLONG g_reveal_at = 0;

bool in_the_middle() { return g_middle; }
bool start_on_bar() { return g_start_on_bar; }
Side side() { return g_side; }
bool auto_hide() { return g_auto_hide; }
static bool is_vertical() { return g_side == Side::Left || g_side == Side::Right; }
static bool is_vertical_wide() { return is_vertical() && g_combine != Combine::Always; }

static void read_align() {
    DWORD v = 0, size = sizeof v;
    g_middle = !RegGetValueW(HKEY_CURRENT_USER, kAdvanced, kAlign, RRF_RT_REG_DWORD, nullptr, &v, &size) && v == 1;
    v = 0, size = sizeof v;
    g_start_on_bar = !RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kStartOnBar, RRF_RT_REG_DWORD, nullptr, &v, &size) && v == 1;
    v = 0, size = sizeof v;
    g_small = !RegGetValueW(HKEY_CURRENT_USER, kAdvanced, kSmall, RRF_RT_REG_DWORD, nullptr, &v, &size) && v == 1;
    v = 0, size = sizeof v;
    const LSTATUS no_peek = RegGetValueW(HKEY_CURRENT_USER, kAdvanced, kNoPeek, RRF_RT_REG_DWORD, nullptr, &v, &size);
    g_peek_enabled = (no_peek != ERROR_SUCCESS) || (v == 0);  // enabled by default unless explicitly disabled
    v = 1, size = sizeof v;
    if (!RegGetValueW(HKEY_CURRENT_USER, kAdvanced, kGlom, RRF_RT_REG_DWORD, nullptr, &v, &size) && v <= 2)
        g_combine = static_cast<Combine>(v);
    else
        g_combine = Combine::WhenFull;
    v = 0, size = sizeof v;
    if (!RegGetValueW(HKEY_CURRENT_USER, kSearchKey, kSearchMode, RRF_RT_REG_DWORD, nullptr, &v, &size) && v <= 2)
        g_search_mode = static_cast<int>(v);
    else
        g_search_mode = 0;
    v = 1, size = sizeof v;
    if (!RegGetValueW(HKEY_CURRENT_USER, kAdvanced, kShowTaskView, RRF_RT_REG_DWORD, nullptr, &v, &size))
        g_show_tasks = v != 0;
    else
        g_show_tasks = true;
    v = 0, size = sizeof v;
    g_end_task = !RegGetValueW(HKEY_CURRENT_USER, kDevSettings, kEndTaskVal, RRF_RT_REG_DWORD, nullptr, &v, &size) && v == 1;
    v = 0, size = sizeof v;
    if (!RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kPosition, RRF_RT_REG_DWORD, nullptr, &v, &size) && v <= 3)
        g_side = static_cast<Side>(v);
    else
        g_side = Side::Bottom;
    v = 0, size = sizeof v;
    g_auto_hide = !RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kAutoHideVal, RRF_RT_REG_DWORD, nullptr, &v, &size) && v == 1;
}

static std::wstring norm_path(const std::wstring &s) {
    std::wstring out = s;
    if (out.rfind(L"\\\\?\\", 0) == 0) out.erase(0, 4);
    for (wchar_t &ch : out)
        if (ch == L'/') ch = L'\\';
    return out;
}

static bool same_path(const std::wstring &a, const std::wstring &b) {
    if (a.empty() || b.empty()) return false;
    std::wstring na = norm_path(a), nb = norm_path(b);
    if (lstrcmpiW(na.c_str(), nb.c_str()) == 0) return true;
    // Treat System32 and SysWOW64 copies of the same Windows executable as the same app.
    auto sys_stem = [](const std::wstring &p) -> const wchar_t * {
        static const wchar_t *kDirs[] = {L"\\Windows\\System32\\", L"\\Windows\\SysWOW64\\"};
        for (const wchar_t *d : kDirs) {
            if (p.size() > 2 && p[1] == L':' && lstrlenW(d) < static_cast<int>(p.size() - 2) &&
                CompareStringOrdinal(p.c_str() + 2, lstrlenW(d), d, lstrlenW(d), TRUE) == CSTR_EQUAL)
                return p.c_str() + 2 + lstrlenW(d);
        }
        return nullptr;
    };
    const wchar_t *sa = sys_stem(na), *sb = sys_stem(nb);
    return sa && sb && lstrcmpiW(sa, sb) == 0;
}

static std::wstring exe_of_window(HWND w) {
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid) return L"";
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return L"";
    wchar_t buf[MAX_PATH] = L"";
    DWORD len = MAX_PATH;
    std::wstring out = (QueryFullProcessImageNameW(p, 0, buf, &len) && len > 0) ? std::wstring(buf, len) : L"";
    CloseHandle(p);
    return out;
}

static std::wstring resolve_link_target(const std::wstring &path) {
    if (path.size() < 4 || lstrcmpiW(path.c_str() + path.size() - 4, L".lnk") != 0) return path;
    std::wstring out;
    IShellLinkW *link = nullptr;
    IPersistFile *file = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void **>(&link)))) {
        wchar_t raw[MAX_PATH] = L"", full[MAX_PATH] = L"";
        if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&file))) &&
            SUCCEEDED(file->Load(path.c_str(), STGM_READ)) &&
            link->GetPath(raw, MAX_PATH, nullptr, SLGP_RAWPATH) == S_OK && raw[0]) {
            ExpandEnvironmentStringsW(raw, full, MAX_PATH);
            out = full;
        }
        if (file) file->Release();
        link->Release();
    }
    return out.empty() ? path : out;
}

static HICON icon_of_path(const std::wstring &path) {
    SHFILEINFOW info{};
    auto list = reinterpret_cast<HIMAGELIST>(SHGetFileInfoW(path.c_str(), 0, &info, sizeof info, SHGFI_SYSICONINDEX | SHGFI_LARGEICON));
    if (list) {
        if (HICON ic = ImageList_GetIcon(list, info.iIcon, ILD_NORMAL)) return ic;
    }
    HICON small_ic = nullptr;
    if (ExtractIconExW(path.c_str(), 0, nullptr, &small_ic, 1) > 0 && small_ic) return small_ic;
    return CopyIcon(LoadIconW(nullptr, IDI_APPLICATION));
}

static std::wstring label_of_path(const std::wstring &path, const std::wstring &target) {
    const wchar_t *fn = PathFindFileNameW(path.c_str());
    std::wstring stem = fn ? fn : path;
    if (size_t dot = stem.rfind(L'.'); dot != std::wstring::npos && dot > 0) stem.resize(dot);
    if (!target.empty() && lstrcmpiW(path.c_str(), target.c_str()) == 0) {
        std::wstring desc = programs::description(target);
        if (!desc.empty()) return desc;
    }
    return stem;
}

static PinnedApp make_pinned(const std::wstring &path, const std::wstring &name_hint = L"", const std::wstring &target_hint = L"") {
    PinnedApp a;
    a.path = path;
    a.target = !target_hint.empty() ? target_hint : resolve_link_target(path);
    a.name = !name_hint.empty() ? name_hint : label_of_path(a.path, a.target);
    a.icon = icon_of_path(a.path);
    return a;
}

static void save_pins() {
    std::wstring all;
    for (const PinnedApp &a : g_pinned) all += a.path + L'\0';
    all += L'\0';
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kTaskbarPins, REG_MULTI_SZ, all.data(), static_cast<DWORD>(all.size() * 2));
}

static void load_pins() {
    for (PinnedApp &a : g_pinned)
        if (a.icon) DestroyIcon(a.icon);
    g_pinned.clear();
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kTaskbarPins, RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < 4)
        return;
    std::vector<wchar_t> data(size / 2 + 2);
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kTaskbarPins, RRF_RT_REG_MULTI_SZ, nullptr, data.data(), &size) != ERROR_SUCCESS)
        return;
    for (const wchar_t *p = data.data(); *p; p += lstrlenW(p) + 1) {
        if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) continue;
        g_pinned.push_back(make_pinned(p));
    }
}

static int find_pin(const std::wstring &path, const std::wstring &target = L"") {
    for (size_t i = 0; i < g_pinned.size(); ++i) {
        if (same_path(g_pinned[i].path, path) || same_path(g_pinned[i].target, path)) return static_cast<int>(i);
        if (!target.empty() && (same_path(g_pinned[i].path, target) || same_path(g_pinned[i].target, target)))
            return static_cast<int>(i);
    }
    return -1;
}

static bool pin_matches(const PinnedApp &pin, const std::wstring &exe) {
    return same_path(exe, pin.target) || same_path(exe, pin.path);
}

static int pin_index_for(const Button &b) {
    if (b.exe.empty()) return -1;
    for (size_t i = 0; i < g_pinned.size(); ++i)
        if (pin_matches(g_pinned[i], b.exe)) return static_cast<int>(i);
    return -1;
}

static std::vector<HWND> running_windows_for(const PinnedApp &pin, bool *has_alert = nullptr) {
    std::vector<HWND> out;
    if (has_alert) *has_alert = false;
    for (const Button &b : g_buttons) {
        if (pin_matches(pin, b.exe)) {
            out.push_back(b.window);
            if (has_alert && b.alert) *has_alert = true;
        }
    }
    return out;
}

bool is_pinned(const std::wstring &path, const std::wstring &target) {
    return find_pin(path, target) >= 0;
}

static void hide_preview();

void toggle_pin(const std::wstring &path, const std::wstring &name, const std::wstring &target) {
    if (path.empty()) return;
    hide_preview();
    int idx = find_pin(path, target);
    if (idx >= 0) {
        if (g_pinned[idx].icon) DestroyIcon(g_pinned[idx].icon);
        g_pinned.erase(g_pinned.begin() + idx);
    } else {
        g_pinned.push_back(make_pinned(path, name, target));
    }
    save_pins();
    changed();
}

// Measured once for a drawing, see measure(): everything on the taskbar asks where it is.
static int g_clock_width;
static wchar_t g_lang[8];  // the input language of the window in front, as the two letters Windows' language indicator shows
static int g_lang_width;

static void measure() {
    wchar_t time[40] = L"", date[40] = L"";
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, time, 40);
    if (!g_small) GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, date, 40, nullptr);
    HDC dc = GetDC(nullptr);
    HGDIOBJ old = SelectObject(dc, ui::font(12));
    auto width = [&](const wchar_t *text) {
        SIZE s{};
        GetTextExtentPoint32W(dc, text, lstrlenW(text), &s);
        return static_cast<int>(s.cx);
    };
    g_clock_width = std::max(px(g_small ? 52 : 64), std::max(width(time), width(date)) + px(16));
    g_lang_width = g_lang[0] ? width(g_lang) + px(16) : 0;
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
}

// Unified taskbar app slot: either a compact pinned icon, an expanded labeled button (for a
// running pinned or unpinned window), or a combined icon-only app group.
struct Slot {
    int pin_index = -1;
    std::vector<HWND> windows;
    bool expanded = false;
    bool alert = false;
    int x = 0, w = 0;
    int progress_state = 0;
    uint16_t progress_val = 0;
};

struct BarLayout {
    bool vert = false;
    bool vert_wide = false;
    int first = 0, right = 0;
    int button = 0, search_w = 0, tasks_w = 0, pin_w = 0, end = 0, clock = 0, icon = 0, status_w = 0, lang_w = 0, tray = 0, arrow = 0;
    int emoji_w = 0, kb_w = 0, pad_w = 0, tools_row_h = 0;
    int pager_w = 0, page = 0, page_count = 1;
    status::Room status = status::Room::Some;
    std::vector<Slot> slots;
};

static int progress_rank(int st) {
    if (st == 4) return 4;  // Error
    if (st == 8) return 3;  // Paused
    if (st == 2) return 2;  // Normal
    if (st == 1) return 1;  // Indeterminate
    return 0;
}

static void merge_slot_progress(BarLayout &l) {
    for (Slot &s : l.slots) {
        int best_st = 0;
        uint16_t best_val = 0;
        for (HWND rw : s.windows) {
            for (const Button &b : g_buttons) {
                if (b.window != rw) continue;
                if (progress_rank(b.progress_state) > progress_rank(best_st)) {
                    best_st = b.progress_state;
                    best_val = b.progress_val;
                } else if (b.progress_state == best_st && b.progress_val > best_val) {
                    best_val = b.progress_val;
                }
                break;
            }
        }
        s.progress_state = best_st;
        s.progress_val = best_val;
    }
}

static BarLayout compute_layout() {
    RECT all = bar();
    BarLayout l{};
    l.vert = is_vertical();
    l.vert_wide = is_vertical_wide();
    l.end = px(10);
    if (!g_clock_width) measure();

    if (l.vert) {
        l.button = g_mouse_ui ? px(g_small ? 26 : (l.vert_wide ? 32 : 34))
                              : px(g_small ? 32 : (l.vert_wide ? 36 : 40));
        l.search_w = g_search_mode ? l.button : 0;
        l.tasks_w = g_show_tasks ? l.button : 0;
        l.pin_w = l.button;
        l.clock = px(g_small ? (g_mouse_ui ? 24 : 26) : (g_mouse_ui ? 34 : 38));
        l.icon = px(g_mouse_ui ? 22 : 26);
        l.status_w = l.vert_wide ? status::height_vertical_wide() : status::height_vertical();
        l.lang_w = g_lang[0] ? px(22) : 0;
        l.emoji_w = 0;
        l.kb_w = 0;
        l.pad_w = 0;
        l.tools_row_h = (l.vert_wide && (l.emoji_w || l.kb_w || l.pad_w)) ? px(34) : 0;
        l.tray = l.vert_wide ? (tray::on_bar() > 0 ? px(30) : 0) : (tray::on_bar() * l.icon);
        l.arrow = tray::count() > tray::on_bar() ? px(26) : 0;
        const int tools_total = l.vert_wide ? l.tools_row_h : (l.emoji_w + l.kb_w + l.pad_w);
        l.first = px(4);
        l.right = all.bottom - l.end - l.clock - l.status_w - l.lang_w - tools_total - l.tray - l.arrow - px(4);

        const int top_fixed = l.button + l.search_w + l.tasks_w;
        const int gap_before_apps = px(4);
        const int avail = std::max(0, l.right - l.first - top_fixed - gap_before_apps);

        if (l.vert_wide) {
            // Expanded vertical taskbar with labels (Windows sidebar style).
            for (int p = 0; p < static_cast<int>(g_pinned.size()); ++p) {
                bool al = false;
                std::vector<HWND> wins = running_windows_for(g_pinned[p], &al);
                if (wins.empty()) {
                    l.slots.push_back({p, {}, true, false, 0, 0});
                } else {
                    for (HWND rw : wins) {
                        bool wal = false;
                        for (const Button &b : g_buttons)
                            if (b.window == rw) wal = b.alert;
                        l.slots.push_back({p, {rw}, true, wal, 0, 0});
                    }
                }
            }
            for (const Button &b : g_buttons) {
                if (pin_index_for(b) >= 0) continue;
                l.slots.push_back({-1, {b.window}, true, b.alert, 0, 0});
            }
        } else {
            // Narrow vertical taskbar: compact icon-only grouped slots.
            for (int p = 0; p < static_cast<int>(g_pinned.size()); ++p) {
                bool al = false;
                std::vector<HWND> wins = running_windows_for(g_pinned[p], &al);
                l.slots.push_back({p, std::move(wins), false, al, 0, 0});
            }
            for (const Button &b : g_buttons) {
                if (pin_index_for(b) >= 0) continue;
                int found = -1;
                if (!b.exe.empty()) {
                    for (size_t i = 0; i < l.slots.size(); ++i) {
                        if (l.slots[i].pin_index >= 0 || l.slots[i].windows.empty()) continue;
                        for (const Button &other : g_buttons) {
                            if (other.window == l.slots[i].windows[0] && same_path(other.exe, b.exe)) {
                                found = static_cast<int>(i);
                                break;
                            }
                        }
                        if (found >= 0) break;
                    }
                }
                if (found >= 0) {
                    l.slots[found].windows.push_back(b.window);
                    l.slots[found].alert |= b.alert;
                } else {
                    l.slots.push_back({-1, {b.window}, false, b.alert, 0, 0});
                }
            }
        }
        const int min_vert = std::max(px(28), l.pin_w);
        int total_need = static_cast<int>(l.slots.size()) * min_vert;
        int eff_avail = avail;
        if (total_need > avail && l.slots.size() > 1) {
            l.pager_w = px(24);
            l.right -= l.pager_w + px(2);
            eff_avail = std::max(min_vert, avail - l.pager_w - px(2));
            const int per_page = std::max(1, eff_avail / min_vert);
            const int total_n = static_cast<int>(l.slots.size());
            l.page_count = (total_n + per_page - 1) / per_page;
            g_app_page = std::clamp(g_app_page, 0, l.page_count - 1);
            l.page = g_app_page;
            const int begin = l.page * per_page;
            const int end_i = std::min(total_n, begin + per_page);
            std::vector<Slot> slice;
            slice.reserve(static_cast<size_t>(end_i - begin));
            for (int i = begin; i < end_i; ++i) slice.push_back(std::move(l.slots[i]));
            l.slots = std::move(slice);
        } else {
            g_app_page = 0;
        }
        const int n = static_cast<int>(l.slots.size());
        const int each = n ? std::min(l.pin_w, std::max(px(24), eff_avail / n)) : l.pin_w;
        for (Slot &s : l.slots) s.w = each;

        int apps_h = 0;
        for (const Slot &s : l.slots) apps_h += s.w;
        if (g_middle) {
            const int span = top_fixed + (l.slots.empty() ? 0 : gap_before_apps + apps_h);
            l.first = std::max(l.first, std::min<int>((all.bottom - span) / 2, l.right - span));
        }
        int cur = l.first + top_fixed + gap_before_apps;
        for (Slot &s : l.slots) {
            s.x = cur;
            cur += s.w;
        }
        merge_slot_progress(l);
        return l;
    }

    l.button = g_mouse_ui ? px(g_small ? 30 : 34) : px(g_small ? 34 : 42);
    l.search_w = g_search_mode == 2 ? (g_mouse_ui ? px(g_small ? 116 : 144) : px(g_small ? 130 : 164))
                                    : (g_search_mode == 1 ? l.button : 0);
    l.tasks_w = g_show_tasks ? l.button : 0;
    l.pin_w = g_mouse_ui ? px(g_small ? 28 : 34) : px(g_small ? 32 : 40);
    l.clock = g_clock_width;
    l.icon = g_mouse_ui ? px(g_small ? 20 : 24) : px(g_small ? 24 : 28);
    l.emoji_w = 0;
    l.kb_w = 0;
    l.pad_w = 0;
    const int tools_total = l.emoji_w + l.kb_w + l.pad_w;
    l.tray = tray::on_bar() * l.icon;
    l.lang_w = g_lang_width;
    // On a phone that is held upright the windows need the room more than the numbers, and where things are shown large there is hardly any.
    const int wide = all.right - 2 * g_edge;
    if (wide >= px(600)) l.status = status::Room::Much;
    const auto left = [&] {
        return wide - l.button - l.tasks_w - l.search_w - l.end - l.clock - status::width(l.status) - l.lang_w - tools_total - l.tray;
    };  // for the windows
    if (left() < px(100) && g_search_mode == 2) l.search_w = l.button;
    if (left() < px(80)) l.search_w = 0;
    if (left() < px(60)) l.status = status::Room::Little;
    if (left() < px(60)) {
        l.button = px(36);
        if (g_show_tasks) l.tasks_w = l.button;
    }
    l.status_w = status::width(l.status);
    all.right -= g_edge;
    l.arrow = tray::count() > tray::on_bar() ? l.icon : 0;
    l.right = all.right - l.end - l.clock - l.status_w - l.lang_w - tools_total - l.tray - l.arrow - px(4);
    l.first = g_edge;

    const int left_fixed = l.button + l.tasks_w + l.search_w;
    const int gap_before_apps = px(2);
    const int avail = std::max(0, l.right - l.first - left_fixed - gap_before_apps);

    // Count idle pins and total running windows to decide Combine::WhenFull.
    const int min_exp_w = px(84);
    int idle_pins = 0, total_running = static_cast<int>(g_buttons.size());
    for (const PinnedApp &pin : g_pinned) {
        if (running_windows_for(pin).empty()) ++idle_pins;
    }
    const bool combined = g_combine == Combine::Always ||
                          (g_combine == Combine::WhenFull && total_running > 0 &&
                           idle_pins * l.pin_w + total_running * min_exp_w > avail);

    auto apply_paging = [&](int min_slot_exp, int min_slot_compact) {
        auto need_of = [&](const Slot &s) { return s.expanded ? min_slot_exp : min_slot_compact; };
        int sum = 0;
        for (const Slot &s : l.slots) sum += need_of(s);
        if (sum <= avail || l.slots.size() <= 1) {
            g_app_page = 0;
            return avail;
        }
        l.pager_w = px(20);
        l.right -= l.pager_w + px(2);
        const int eff = std::max(min_slot_compact, avail - l.pager_w - px(2));
        std::vector<std::pair<int, int>> pages;
        int idx = 0, total_n = static_cast<int>(l.slots.size());
        while (idx < total_n) {
            int start = idx, used = 0;
            while (idx < total_n) {
                int w = need_of(l.slots[idx]);
                if (idx > start && used + w > eff) break;
                used += w;
                ++idx;
            }
            pages.push_back({start, idx});
        }
        l.page_count = std::max(1, static_cast<int>(pages.size()));
        g_app_page = std::clamp(g_app_page, 0, l.page_count - 1);
        l.page = g_app_page;
        auto [b, e] = pages[l.page];
        std::vector<Slot> slice;
        slice.reserve(static_cast<size_t>(e - b));
        for (int i = b; i < e; ++i) slice.push_back(std::move(l.slots[i]));
        l.slots = std::move(slice);
        return eff;
    };

    if (!combined) {
        // Expanded mode: closed pins stay compact; running pins expand in-place and shrink smoothly down to min_exp_w, then page.
        for (int p = 0; p < static_cast<int>(g_pinned.size()); ++p) {
            bool any_alert = false;
            std::vector<HWND> wins = running_windows_for(g_pinned[p], &any_alert);
            if (wins.empty()) {
                l.slots.push_back({p, {}, false, false, 0, 0});
            } else {
                for (HWND rw : wins) {
                    bool al = false;
                    for (const Button &b : g_buttons)
                        if (b.window == rw) al = b.alert;
                    l.slots.push_back({p, {rw}, true, al, 0, 0});
                }
            }
        }
        for (const Button &b : g_buttons) {
            if (pin_index_for(b) >= 0) continue;
            l.slots.push_back({-1, {b.window}, true, b.alert, 0, 0});
        }
        const int eff_avail = apply_paging(min_exp_w, l.pin_w);
        int compact_n = 0, exp_n = 0;
        for (const Slot &s : l.slots)
            if (s.expanded) ++exp_n;
            else ++compact_n;
        const int compact_w = compact_n * l.pin_w;
        const int exp_room = std::max(0, eff_avail - compact_w);
        const int each_exp = exp_n ? std::clamp(exp_room / exp_n, px(48), px(172)) : 0;
        for (Slot &s : l.slots) s.w = s.expanded ? each_exp : l.pin_w;
    } else {
        // Combined icon-only mode: every pinned app is 1 icon; unpinned windows group by executable; overflow pages cleanly.
        for (int p = 0; p < static_cast<int>(g_pinned.size()); ++p) {
            bool al = false;
            std::vector<HWND> wins = running_windows_for(g_pinned[p], &al);
            l.slots.push_back({p, std::move(wins), false, al, 0, 0});
        }
        for (const Button &b : g_buttons) {
            if (pin_index_for(b) >= 0) continue;
            int found = -1;
            if (!b.exe.empty()) {
                for (size_t i = 0; i < l.slots.size(); ++i) {
                    if (l.slots[i].pin_index >= 0 || l.slots[i].windows.empty()) continue;
                    // Find exe of the group's first window.
                    for (const Button &other : g_buttons) {
                        if (other.window == l.slots[i].windows[0] && same_path(other.exe, b.exe)) {
                            found = static_cast<int>(i);
                            break;
                        }
                    }
                    if (found >= 0) break;
                }
            }
            if (found >= 0) {
                l.slots[found].windows.push_back(b.window);
                l.slots[found].alert |= b.alert;
            } else {
                l.slots.push_back({-1, {b.window}, false, b.alert, 0, 0});
            }
        }
        const int eff_avail = apply_paging(l.pin_w, l.pin_w);
        const int n = static_cast<int>(l.slots.size());
        const int each = n ? std::min(l.pin_w, std::max(px(24), eff_avail / n)) : l.pin_w;
        for (Slot &s : l.slots) s.w = each;
    }

    int apps_w = 0;
    for (const Slot &s : l.slots) apps_w += s.w;
    if (g_middle) {
        const int wide = left_fixed + (l.slots.empty() ? 0 : gap_before_apps + apps_w);
        l.first = std::max(l.first, std::min<int>((all.right + g_edge - wide) / 2, l.right - wide));
    }
    int cur_x = l.first + left_fixed + gap_before_apps;
    for (Slot &s : l.slots) {
        s.x = cur_x;
        cur_x += s.w;
    }
    merge_slot_progress(l);
    return l;
}

// The window whose input language the indicator shows: the program in front, or the one that was until the shell took the front.
static HWND front_window() {
    HWND front = GetForegroundWindow();
    if (front && front != g_desktop && GetWindowThreadProcessId(front, nullptr) != GetCurrentThreadId()) return front;
    return g_active && IsWindow(g_active) ? g_active : nullptr;
}

static void read_language() {
    HWND front = front_window();
    const DWORD tid = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    const LANGID lang = static_cast<LANGID>(LOWORD(GetKeyboardLayout(tid)));
    wchar_t code[16] = L"";
    // As on Windows it is there only where there is something to choose. The room on a phone's taskbar is small.
    if (GetKeyboardLayoutList(0, nullptr) > 1) GetLocaleInfoW(MAKELCID(lang, SORT_DEFAULT), LOCALE_SISO639LANGNAME, code, 16);
    CharUpperW(code);
    lstrcpynW(g_lang, code, 8);
}

static RECT rect_of(const BarLayout &l, Place p) {
    const RECT all = bar();
    auto span = [&](int a, int b) -> RECT {
        if (b <= a) return {};
        return l.vert ? RECT{0, a, all.right, b} : RECT{a, 0, b, all.bottom};
    };
    const int tail = l.vert ? all.bottom : (all.right - g_edge);
    const int after_start = l.first + l.button;
    const int after_search = after_start + l.search_w;
    const int after_tasks = after_search + l.tasks_w;

    const int desk_a = tail - l.end;
    const int clock_a = desk_a - l.clock;
    const int status_a = clock_a - l.status_w;
    const int lang_a = status_a - l.lang_w;

    if (l.vert_wide) {
        const int tools_a = lang_a - l.tools_row_h;
        const int tray_a = tools_a - l.tray;
        const int overflow_a = tray_a - l.arrow;
        const int pager_a = overflow_a - l.pager_w - (l.pager_w ? px(2) : 0);
        switch (p.part) {
            case Part::Start: return span(l.first, after_start);
            case Part::Search: return l.search_w ? span(after_start, after_search) : RECT{};
            case Part::Tasks: return l.tasks_w ? span(after_search, after_tasks) : RECT{};
            case Part::App:
                if (p.index >= 0 && p.index < static_cast<int>(l.slots.size()))
                    return span(l.slots[p.index].x, l.slots[p.index].x + l.slots[p.index].w);
                return {};
            case Part::PageUp: return l.pager_w ? RECT{px(4), pager_a, all.right / 2, pager_a + l.pager_w} : RECT{};
            case Part::PageDown: return l.pager_w ? RECT{all.right / 2, pager_a, all.right - px(4), pager_a + l.pager_w} : RECT{};
            case Part::Desktop: return span(desk_a, tail);
            case Part::Clock: return span(clock_a, desk_a);
            case Part::Status: return span(status_a, clock_a);
            case Part::Lang: return l.lang_w ? span(lang_a, status_a) : RECT{};
            case Part::Overflow: return l.arrow ? span(overflow_a, tray_a) : RECT{};
            case Part::Tray: {
                const int cnt = tray::on_bar();
                if (p.index < 0 || p.index >= cnt || !l.tray) return {};
                const int cell = std::min<int>(px(30), std::max<int>(px(20), (all.right - px(12)) / cnt));
                const int start_x = (all.right - cnt * cell) / 2;
                return {start_x + p.index * cell, tray_a, start_x + (p.index + 1) * cell, tools_a};
            }
            case Part::Emoji:
            case Part::Keyboard:
            case Part::Touchpad: {
                if (!l.tools_row_h) return {};
                Part list[3];
                int cnt = 0;
                if (l.emoji_w) list[cnt++] = Part::Emoji;
                if (l.kb_w) list[cnt++] = Part::Keyboard;
                if (l.pad_w) list[cnt++] = Part::Touchpad;
                int idx = -1;
                for (int i = 0; i < cnt; ++i)
                    if (list[i] == p.part) idx = i;
                if (idx < 0) return {};
                const int cell = std::min<int>(px(44), (all.right - px(16)) / cnt);
                const int gap = cnt > 1 ? px(8) : 0;
                const int total = cnt * cell + (cnt - 1) * gap;
                const int start_x = (all.right - total) / 2 + idx * (cell + gap);
                return {start_x, tools_a, start_x + cell, lang_a};
            }
            default: return {};
        }
    }

    const int pad_a = lang_a - l.pad_w;
    const int kb_a = pad_a - l.kb_w;
    const int emoji_a = kb_a - l.emoji_w;
    const int tray_a = emoji_a - l.tray;
    const int overflow_a = tray_a - l.arrow;
    const int pager_a = overflow_a - l.pager_w - (l.pager_w ? px(2) : 0);

    switch (p.part) {
        case Part::Start: return span(l.first, after_start);
        case Part::Search: return l.search_w ? span(after_start, after_search) : RECT{};
        case Part::Tasks: return l.tasks_w ? span(after_search, after_tasks) : RECT{};
        case Part::App:
            if (p.index >= 0 && p.index < static_cast<int>(l.slots.size()))
                return span(l.slots[p.index].x, l.slots[p.index].x + l.slots[p.index].w);
            return {};
        case Part::PageUp:
            if (!l.pager_w) return {};
            return l.vert ? RECT{px(2), pager_a, all.right / 2, pager_a + l.pager_w}
                          : RECT{pager_a, px(2), pager_a + l.pager_w, all.bottom / 2};
        case Part::PageDown:
            if (!l.pager_w) return {};
            return l.vert ? RECT{all.right / 2, pager_a, all.right - px(2), pager_a + l.pager_w}
                          : RECT{pager_a, all.bottom / 2, pager_a + l.pager_w, all.bottom - px(2)};
        case Part::Desktop: return span(desk_a, tail);
        case Part::Clock: return span(clock_a, desk_a);
        case Part::Status: return span(status_a, clock_a);
        case Part::Lang: return l.lang_w ? span(lang_a, status_a) : RECT{};
        case Part::Touchpad: return l.pad_w ? span(pad_a, lang_a) : RECT{};
        case Part::Keyboard: return l.kb_w ? span(kb_a, pad_a) : RECT{};
        case Part::Emoji: return l.emoji_w ? span(emoji_a, kb_a) : RECT{};
        case Part::Tray:
            if (p.index >= 0 && p.index < tray::on_bar())
                return span(tray_a + p.index * l.icon, tray_a + (p.index + 1) * l.icon);
            return {};
        case Part::Overflow: return l.arrow ? span(overflow_a, tray_a) : RECT{};
        default: return {};
    }
}

static RECT rect_of(Place p) { return rect_of(compute_layout(), p); }

static Place place_at(POINT pt) {
    const RECT all = bar();
    const BarLayout l = compute_layout();
    pt.x = std::clamp<int>(pt.x, 0, std::max<int>(0, all.right - 1));
    pt.y = std::clamp<int>(pt.y, 0, std::max<int>(0, all.bottom - 1));
    auto in = [&](Place p) {
        RECT r = rect_of(l, p);
        return !IsRectEmpty(&r) && PtInRect(&r, pt);
    };
    for (Part p : {Part::Start, Part::Search, Part::Tasks, Part::PageUp, Part::PageDown, Part::Desktop, Part::Clock, Part::Lang,
                   Part::Touchpad, Part::Keyboard, Part::Emoji, Part::Status, Part::Overflow})
        if (in({p})) return {p};
    for (int i = 0; i < tray::on_bar(); i++)
        if (in({Part::Tray, i})) return {Part::Tray, i};
    for (int i = 0; i < static_cast<int>(l.slots.size()); i++)
        if (in({Part::App, i})) return {Part::App, i};
    return {};
}

static RECT on_screen(Place p) {
    RECT r = rect_of(p);
    if (Canvas::from_right && !is_vertical()) r = {bar().right - r.right, r.top, bar().right - r.left, r.bottom};
    MapWindowPoints(g_window, nullptr, reinterpret_cast<POINT *>(&r), 2);
    return r;
}

int arrow() {
    const RECT r = rect_of({Part::Overflow});
    return is_vertical() ? (r.top + r.bottom) / 2 : (r.left + r.right) / 2;
}

RECT tray_rect(int i) { return on_screen(i < tray::on_bar() ? Place{Part::Tray, i} : Place{Part::Overflow}); }

static constexpr UINT kDrawBar = WM_APP + 20;
static bool g_draw_queued = false;
static void draw_bar();

void changed() {
    if (!g_window || g_draw_queued) return;
    g_draw_queued = true;
    PostMessageW(g_window, kDrawBar, 0, 0);
}

static void refresh();

void refresh_now() {
    refresh();
    changed();
}

bool on_taskbar(HWND w) {
    if (!IsWindowVisible(w) || w == g_window || w == g_desktop) return false;
    LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
    if (ex & WS_EX_APPWINDOW) return !switcher::away(w);
    return !(ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) && !GetWindow(w, GW_OWNER) && GetWindowTextLengthW(w) > 0 && !switcher::away(w);
}

// A window that covers the whole screen, as a video or a game does, has it to itself.
static bool whole_screen(HWND w) {
    if (!w || w == g_desktop || !IsWindowVisible(w) || GetWindowThreadProcessId(w, nullptr) == GetCurrentThreadId()) return false;
    RECT r;
    GetWindowRect(w, &r);
    return r.left <= 0 && r.top <= 0 && r.right >= GetSystemMetrics(SM_CXSCREEN) && r.bottom >= GetSystemMetrics(SM_CYSCREEN);
}

static void place();
static void close_popup();
static void fit_popups();

// Another shell with a taskbar of its own hides this one, as it does with Explorer's. It stays hidden then: showing it again
// and again would have the two flicker. It comes back when those that may have hidden it, who have a window on top, are gone.
static bool g_away;                    // hidden by ourselves
static std::vector<HANDLE> g_hiders;  // processes

static bool hidden_by_others() {
    static ULONGLONG since;  // when nobody was seen; one that starts gets a little time for its window
    if (g_away || g_auto_hide) return false;
    if (IsWindowVisible(g_window)) {
        since = 0;
        for (HANDLE h : g_hiders) CloseHandle(h);
        g_hiders.clear();
        const RECT work = ui::work_area();
        const int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        if (work.left > g_edge || work.top > 0 || work.right < sw - g_edge || work.bottom < sh) return false;
        place();  // who hid it has given back the whole screen
        return true;
    }
    if (g_hiders.empty()) {
        std::vector<DWORD> ids;
        EnumWindows([](HWND w, LPARAM p) -> BOOL {
            auto &ids = *reinterpret_cast<std::vector<DWORD> *>(p);
            DWORD id = 0;
            GetWindowThreadProcessId(w, &id);
            if (IsWindowVisible(w) && (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOPMOST) && id != GetCurrentProcessId() && std::find(ids.begin(), ids.end(), id) == ids.end())
                ids.push_back(id);
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ids));
        for (DWORD id : ids)
            if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, id)) g_hiders.push_back(h);
    }
    if (std::any_of(g_hiders.begin(), g_hiders.end(), [](HANDLE h) { return WaitForSingleObject(h, 0) == WAIT_TIMEOUT; })) return true;
    for (HANDLE h : g_hiders) CloseHandle(h);
    g_hiders.clear();
    if (!since) since = GetTickCount64();
    if (GetTickCount64() - since < 3000) return true;
    place();
    return false;
}

// Brings the list up to date; windows keep their places and new ones go last.
static void refresh() {
    switcher::tidy();
    switcher::follow(GetForegroundWindow());  // a program may have brought its window to the front
    std::vector<HWND> now;
    EnumWindows([](HWND w, LPARAM p) -> BOOL {
        if (on_taskbar(w)) reinterpret_cast<std::vector<HWND> *>(p)->push_back(w);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&now));
    std::erase_if(g_buttons, [&](const Button &b) { return std::find(now.begin(), now.end(), b.window) == now.end(); });
    for (size_t i = now.size(); i-- > 0;)
        if (std::none_of(g_buttons.begin(), g_buttons.end(), [&](const Button &b) { return b.window == now[i]; })) {
            g_buttons.push_back({now[i], false, exe_of_window(now[i]), 0, 0, 0, false});
            if (g_tb_created) {
                PostMessageW(now[i], g_tb_created, 0, 0);
                g_buttons.back().tb_notified = true;
            }
        }
    for (auto *list : {&g_put_away, &g_peeked})
        for (PutAway &p : *list) p.gone |= IsIconic(p.window) != 0;
    HWND front = GetForegroundWindow();
    // The window in front stays marked under the shell's own popups.
    DWORD process = 0;
    GetWindowThreadProcessId(front, &process);
    if (HWND top = front ? GetAncestor(front, GA_ROOTOWNER) : nullptr; top && on_taskbar(top)) g_active = top;
    else if (process != GetCurrentProcessId() || front == g_desktop) g_active = nullptr;
    for (Button &b : g_buttons)
        if (b.window == g_active) b.alert = false;
    const bool away = whole_screen(front ? GetAncestor(front, GA_ROOT) : nullptr);
    if (!hidden_by_others() && away != g_away) {
        g_away = away;
        if (away) {
            g_auto_revealed = false;
            g_auto_hiding = false;
            KillTimer(g_window, kAutoHide);
            KillTimer(g_window, kAutoSlide);
            ShowWindow(g_window, SW_HIDE);
            if (g_sensor) ShowWindow(g_sensor, SW_HIDE);
        } else if (g_auto_hide) {
            if (g_sensor) ShowWindow(g_sensor, SW_SHOWNOACTIVATE);
        } else {
            ShowWindow(g_window, SW_SHOWNOACTIVATE);
        }
    }
}

// The app has a handle at the edge for the same menu as Quick Settings. It shows it only while the taskbar cannot be reached: under a
// program with the whole screen, auto-hidden, or another taskbar. What is told is where Quick Settings is, in thousandths of the screen's width.
static void tell_reach() {
    static int told = -1;
    int at = 0;
    if (IsWindowVisible(g_window)) {
        const RECT r = on_screen({Part::Status});
        const POINT middle{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
        DWORD process = 0;
        if (HWND there = WindowFromPoint(middle)) GetWindowThreadProcessId(there, &process);
        if (process == GetCurrentProcessId()) at = std::max(1, static_cast<int>(middle.x * 1000 / std::max(1, GetSystemMetrics(SM_CXSCREEN))));
    }
    if (at != told && ui::to_android(L"taskbar", std::to_wstring(at).c_str())) told = at;
}

static void sync_progress_timer() {
    const bool any_indet = std::any_of(g_buttons.begin(), g_buttons.end(), [](const Button &b) { return b.progress_state == 1; });
    if (any_indet) SetTimer(g_window, kProgressAnim, 33, nullptr);
    else KillTimer(g_window, kProgressAnim);
}

// Verified from Windows 11 explorerframe.dll CTaskbarList::SetProgressValue (0x440) and SetProgressState (0x441).
static LRESULT CALLBACK taskband_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == 0x0440 || msg == 0x0441) {
        HWND target = reinterpret_cast<HWND>(wp);
        for (Button &b : g_buttons) {
            if (b.window != target) continue;
            if (msg == 0x0440) {
                const uint32_t v = static_cast<uint32_t>(lp);
                b.progress_val = static_cast<uint16_t>(std::min<uint32_t>(v, 0xFFFEu));
                if (b.progress_state == 0 || b.progress_state == 1) b.progress_state = 2;
            } else {
                const int st = static_cast<int>(lp);
                b.progress_state = (st == 1 || st == 2 || st == 4 || st == 8) ? st : 0;
                if (b.progress_state == 0) b.progress_val = 0;
            }
            sync_progress_timer();
            changed();
            break;
        }
        return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

HICON icon_of(HWND w) {
    DWORD_PTR icon = 0;
    static const WPARAM kinds[] = {ICON_SMALL2, ICON_SMALL, ICON_BIG};
    for (WPARAM kind : kinds)
        if (SendMessageTimeoutW(w, WM_GETICON, kind, 0, SMTO_ABORTIFHUNG, 50, &icon) && icon)
            return reinterpret_cast<HICON>(icon);
    if (ULONG_PTR c = GetClassLongPtrW(w, GCLP_HICONSM)) return reinterpret_cast<HICON>(c);
    if (ULONG_PTR c = GetClassLongPtrW(w, GCLP_HICON)) return reinterpret_cast<HICON>(c);
    return LoadIconW(nullptr, IDI_APPLICATION);
}

static void title_of(HWND w, wchar_t (&title)[128]) {
    title[0] = 0;
    InternalGetWindowText(w, title, 128);
}

// Once a second: draws again only if something looks different. Nothing else would let the phone rest.
static void look_again() {
    static std::wstring last;
    static int count;
    static std::vector<HICON> icons;
    refresh();
    wchar_t text[128];
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, text, 128);
    std::wstring now = text;
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, text, 128, nullptr);
    now += text;
    if (count++ % 5 == 0) {  // asks the programs
        icons.clear();
        for (const Button &b : g_buttons) icons.push_back(icon_of(b.window));
    }
    for (const Button &b : g_buttons) {
        title_of(b.window, text);
        now += L'\n';
        now += text;
        wsprintfW(text, L"\t%p %d %d %d", b.window, b.alert, b.window == g_active, IsIconic(b.window));
        now += text;
    }
    for (HICON i : icons) {
        wsprintfW(text, L" %p", i);
        now += text;
    }
    if (now == last) return;
    last = now;
    changed();
}

// ---- drawing ------------------------------------------------------------------------------------

static void draw_bar() {
    if (!g_window) return;
    RECT all = bar();
    if (all.right <= 0 || all.bottom <= 0) return;
    measure();
    const BarLayout layout = compute_layout();
    Canvas c(all.right, all.bottom);
    c.fill(all, ui::kBar);
    if (g_side == Side::Bottom) c.fill({0, 0, all.right, 1}, ui::kBorder);
    else if (g_side == Side::Top) c.fill({0, all.bottom - 1, all.right, all.bottom}, ui::kBorder);
    else if (g_side == Side::Left) c.fill({all.right - 1, 0, all.right, all.bottom}, ui::kBorder);
    else c.fill({0, 0, 1, all.bottom}, ui::kBorder);

    auto back = [&](const RECT &r, COLORREF color) {
        if (layout.vert) c.round({r.left + px(3), r.top + px(2), r.right - px(3), r.bottom - px(2)}, px(4), color);
        else c.round({r.left + px(2), r.top + px(3), r.right - px(2), r.bottom - px(3)}, px(4), color);
    };
    if (g_hover.part != Part::None && g_hover.part != Part::Desktop && g_hover.part != Part::App &&
        g_hover.part != Part::Search && g_hover.part != Part::Status &&
        g_hover.part != Part::PageUp && g_hover.part != Part::PageDown)
        back(rect_of(layout, g_hover), ui::kHover);

    RECT start = rect_of(layout, {Part::Start});
    const bool start_press = g_pressed.part == Part::Start;
    if (start::shown() || start_press) back(start, ui::kActive);
    const int pshift = start_press ? px(1) : 0;
    int pane = g_mouse_ui ? px(g_small ? 6 : 8) : px(g_small ? 7 : 9), gap = px(1);
    int cx = layout.vert_wide ? (start.left + px(22)) : ((start.left + start.right) / 2);
    int cy = (start.top + start.bottom) / 2 + pshift;
    for (int row = 0; row < 2; row++)
        for (int col = 0; col < 2; col++) {
            int x = col ? cx + gap : cx - gap - pane, y = row ? cy + gap : cy - gap - pane;
            c.round({x, y, x + pane, y + pane}, px(1), ui::kAccent);
        }
    if (layout.vert_wide)
        c.text(ui::word(ui::Word::Start), {start.left + px(40), start.top, start.right - px(8), start.bottom}, ui::kText, ui::font(12));

    if (layout.search_w) {
        RECT sr = rect_of(layout, {Part::Search});
        const bool sr_press = g_pressed.part == Part::Search;
        const bool box_style = !layout.vert && g_search_mode == 2 && layout.search_w > layout.button;
        if (box_style) {
            RECT pill{sr.left + px(4), sr.top + px(g_small ? 4 : 6), sr.right - px(4), sr.bottom - px(g_small ? 4 : 6)};
            const int rad = (pill.bottom - pill.top) / 2;
            c.round(pill, rad, (start::shown() || sr_press) ? ui::kActive : (g_hover.part == Part::Search ? ui::kHover : ui::kField));
            c.symbol(0xE721, {pill.left + px(6), pill.top, pill.left + px(28), pill.bottom},
                     start::shown() ? ui::kAccent : ui::kFaint, g_small ? 11 : 12);
            c.text(ui::word(ui::Word::SearchHint), {pill.left + px(30), pill.top, pill.right - px(10), pill.bottom},
                   ui::kFaint, ui::font(g_small ? 11 : 12));
        } else if (layout.vert_wide) {
            if (start::shown() || sr_press) back(sr, ui::kActive);
            else if (g_hover.part == Part::Search) back(sr, ui::kHover);
            c.symbol(0xE721, {sr.left + px(10), sr.top + (sr_press ? px(1) : 0), sr.left + px(34), sr.bottom},
                     start::shown() ? ui::kAccent : ui::kText, g_small ? 13 : 15);
            c.text(text_of(Text::SearchMode), {sr.left + px(40), sr.top, sr.right - px(8), sr.bottom}, ui::kText, ui::font(12));
        } else {
            if (start::shown() || sr_press) back(sr, ui::kActive);
            else if (g_hover.part == Part::Search) back(sr, ui::kHover);
            RECT ir = sr;
            if (sr_press) OffsetRect(&ir, 0, px(1));
            c.symbol(0xE721, ir, start::shown() ? ui::kAccent : ui::kText, g_small ? 14 : 16);
        }
    }

    if (layout.tasks_w) {
        RECT tr = rect_of(layout, {Part::Tasks});
        const bool tr_press = g_pressed.part == Part::Tasks;
        if (switcher::shown() || tr_press) back(tr, ui::kActive);
        if (layout.vert_wide) {
            c.symbol(0xE7C4, {tr.left + px(10), tr.top + (tr_press ? px(1) : 0), tr.left + px(34), tr.bottom}, ui::kText, g_small ? 13 : 15);
            c.text(text_of(Text::ShowTaskView), {tr.left + px(40), tr.top, tr.right - px(8), tr.bottom}, ui::kText, ui::font(12));
        } else {
            RECT ir = tr;
            if (tr_press) OffsetRect(&ir, 0, px(1));
            c.symbol(0xE7C4, ir, ui::kText, g_small ? 14 : 16);
        }
    }

    auto draw_progress = [&](const RECT &r, int st, uint16_t val) {
        if (!st) return;
        const RECT box = layout.vert
            ? RECT{r.left + px(3), r.top + px(2), r.right - px(3), r.bottom - px(2)}
            : RECT{r.left + px(2), r.top + px(3), r.right - px(2), r.bottom - px(3)};
        const COLORREF fill_col = st == 4 ? RGB(196, 43, 28) : (st == 8 ? RGB(202, 138, 4) : RGB(22, 163, 74));
        const COLORREF bar_col = st == 4 ? RGB(239, 68, 68) : (st == 8 ? RGB(250, 204, 21) : RGB(34, 197, 94));
        const int bw = std::max<int>(1, box.right - box.left);
        if (st == 1) {  // TBPF_INDETERMINATE sweeping animation
            const float phase = static_cast<float>(GetTickCount64() % 1400) / 1400.0f;
            const int seg = std::max<int>(px(14), bw / 3);
            const int sx = box.left + static_cast<int>((bw + seg) * phase) - seg;
            RECT glow{std::max<int>(box.left, sx), box.top, std::min<int>(box.right, sx + seg), box.bottom};
            if (glow.right > glow.left) {
                c.round(glow, px(4), fill_col, 72);
                c.round({glow.left, box.bottom - px(3), glow.right, box.bottom}, px(1), bar_col);
            }
        } else {
            const float frac = std::clamp(static_cast<float>(val) / 65534.0f, 0.0f, 1.0f);
            const int fw = std::max<int>(px(4), static_cast<int>(bw * frac));
            c.round({box.left, box.top, box.left + fw, box.bottom}, px(4), fill_col, 78);
            c.round({box.left, box.bottom - px(3), box.left + fw, box.bottom}, px(1), bar_col);
        }
    };

    for (int i = 0; i < static_cast<int>(layout.slots.size()); i++) {
        const Slot &s = layout.slots[i];
        RECT r = rect_of(layout, {Part::App, i});
        bool active = std::any_of(s.windows.begin(), s.windows.end(), [](HWND rw) { return rw == g_active && !IsIconic(rw); });
        bool hover = g_hover == Place{Part::App, i};
        bool pressed = g_pressed == Place{Part::App, i};
        bool dragged = g_dragging_bar && g_drag_place == Place{Part::App, i};
        if (dragged) {
            c.round({r.left + px(4), r.top + px(4), r.right - px(4), r.bottom - px(4)}, px(4), ui::kHover, 65);
            continue;
        }
        const bool multi = s.windows.size() > 1;
        const bool lit = active || hover || s.alert || pressed;
        const bool stack_vert = layout.vert && !layout.vert_wide;
        if (multi) {
            RECT box = layout.vert
                ? RECT{r.left + px(3), r.top + px(2), r.right - px(3), r.bottom - px(2)}
                : RECT{r.left + px(2), r.top + px(3), r.right - px(2), r.bottom - px(3)};
            const int shift = px(4);
            RECT front = stack_vert
                ? RECT{box.left, box.top, box.right, std::max<int>(box.top + px(12), box.bottom - shift)}
                : RECT{box.left, box.top, std::max<int>(box.left + px(12), box.right - shift), box.bottom};
            RECT back2 = stack_vert
                ? RECT{box.left + px(2), box.top + shift, box.right - px(2), box.bottom}
                : RECT{box.left + shift, box.top + px(2), box.right, box.bottom - px(2)};
            if (s.windows.size() >= 3) {
                RECT back3 = stack_vert
                    ? RECT{box.left + px(4), box.top + shift + px(2), box.right - px(4), std::min<int>(r.bottom - 1, box.bottom + px(2))}
                    : RECT{box.left + shift + px(2), box.top + px(4), std::min<int>(r.right - 1, box.right + px(2)), box.bottom - px(4)};
                c.round(back3, px(4), ui::kBorder, lit ? 165 : 105);
            }
            // Peeking stacked card behind the main tile (Windows 11 multi-window stack).
            c.round(back2, px(4), ui::kBorder, lit ? 225 : 165);
            if (back2.right - back2.left > 2 && back2.bottom - back2.top > 2)
                c.round({back2.left + 1, back2.top + 1, back2.right - 1, back2.bottom - 1}, px(3), ui::kHover, lit ? 205 : 120);
            // Crisp 1px separation groove between front card and back card.
            RECT sep = stack_vert
                ? RECT{front.left, front.top, front.right, front.bottom + 1}
                : RECT{front.left, front.top, front.right + 1, front.bottom};
            c.round(sep, px(4), ui::kBar, 220);
            // Front card surface + subtle edge highlight.
            c.round(front, px(4), ui::kBorder, lit ? 215 : 140);
            if (front.right - front.left > 2 && front.bottom - front.top > 2) {
                RECT inner{front.left + 1, front.top + 1, front.right - 1, front.bottom - 1};
                if (lit) c.round(inner, px(3), s.alert ? ui::kAlert : (active || pressed) ? ui::kActive : ui::kHover);
                else c.round(inner, px(3), ui::kHover, 95);
            }
        } else if (lit) {
            back(r, s.alert ? ui::kAlert : (active || pressed) ? ui::kActive : ui::kHover);
        }
        draw_progress(r, s.progress_state, s.progress_val);

        // Publish the actual icon centre in desktop pixels, including centred and crowded layouts.
        const int multi_dx = (multi && !stack_vert) ? -px(2) : 0;
        const int multi_dy = (multi && stack_vert) ? -px(2) : 0;
        const int icon_cx = layout.vert_wide ? (r.left + px(22))
                            : (layout.vert ? (r.left + r.right) / 2
                                           : (s.expanded ? r.left + px(10) + px(16) / 2 : (r.left + r.right) / 2 + multi_dx));
        POINT pt{icon_cx, (r.top + r.bottom) / 2 + multi_dy};
        if (ClientToScreen(g_window, &pt)) {
            const ULONG_PTR anchor = MAKELONG(pt.x, pt.y);
            for (Button &b : g_buttons)
                if (anchor != b.anchor && std::find(s.windows.begin(), s.windows.end(), b.window) != s.windows.end() &&
                    SetPropW(b.window, L"PocketNT.TaskbarIcon", reinterpret_cast<HANDLE>(anchor)))
                    b.anchor = anchor;
        }

        const int pdy = pressed ? px(1) : 0;
        if (layout.vert_wide) {
            const int side = px(g_small ? 16 : 18);
            const int ix = r.left + px(13);
            HICON ic = (!s.windows.empty() ? icon_of(s.windows[0]) : nullptr);
            if (!ic && s.pin_index >= 0) ic = g_pinned[s.pin_index].icon;
            c.icon(ic, ix, (r.top + r.bottom - side) / 2 + pdy, side);
            wchar_t title[128] = L"";
            if (!s.windows.empty()) title_of(s.windows[0], title);
            else if (s.pin_index >= 0) lstrcpynW(title, g_pinned[s.pin_index].name.c_str(), 128);
            c.text(title, {ix + side + px(8), r.top, r.right - px(multi ? 12 : 8), r.bottom}, ui::kText, ui::font(12));
            if (!s.windows.empty() && !s.progress_state) {
                int len = active ? px(16) : px(6), mid = (r.top + r.bottom) / 2;
                int px0 = g_side == Side::Right ? (r.right - px(multi ? 10 : 6)) : (r.left + px(3));
                c.round({px0, mid - len / 2, px0 + px(3), mid + len / 2}, px(1), active ? ui::kAccent : ui::kFaint);
            }
        } else if (!layout.vert && s.expanded && !s.windows.empty()) {
            HWND rw = s.windows[0];
            int side = px(16), x = r.left + px(10);
            HICON ic = icon_of(rw);
            if (!ic && s.pin_index >= 0) ic = g_pinned[s.pin_index].icon;
            c.icon(ic, x, (r.bottom - side) / 2 + pdy, side);
            wchar_t title[128];
            title_of(rw, title);
            c.text(title, {x + side + px(8), r.top, r.right - px(multi ? 12 : 8), r.bottom - px(1)}, ui::kText, ui::font(12));
            if (!s.progress_state) {
                int len = active ? px(16) : px(6), mid = x + side / 2;  // centered directly under the icon!
                int py = g_side == Side::Top ? r.top + px(3) : (r.bottom - px(6));
                c.round({mid - len / 2, py, mid + len / 2, py + px(3)}, px(1), active ? ui::kAccent : ui::kFaint);
            }
        } else {
            int side = g_mouse_ui ? px(g_small ? 15 : 18) : px(g_small ? 16 : 20);
            HICON ic = (s.pin_index >= 0 && g_pinned[s.pin_index].icon) ? g_pinned[s.pin_index].icon
                       : (!s.windows.empty() ? icon_of(s.windows[0]) : nullptr);
            c.icon(ic, (r.left + r.right - side) / 2 + multi_dx, (r.top + r.bottom - side) / 2 + multi_dy + pdy, side);
            if (!s.windows.empty() && !s.progress_state) {
                if (layout.vert) {
                    int len = active ? px(16) : px(6), mid = (r.top + r.bottom) / 2 + multi_dy;
                    int px0 = g_side == Side::Right ? (r.right - px(5)) : (r.left + px(2));
                    c.round({px0, mid - len / 2, px0 + px(3), mid + len / 2}, px(1), active ? ui::kAccent : ui::kFaint);
                } else {
                    int len = active ? px(16) : px(6), mid = (r.left + r.right) / 2 + multi_dx;
                    int py = g_side == Side::Top ? r.top + px(2) : (r.bottom - px(5));
                    c.round({mid - len / 2, py, mid + len / 2, py + px(3)}, px(1), active ? ui::kAccent : ui::kFaint);
                }
            }
        }
    }

    if (layout.pager_w && layout.page_count > 1) {
        const RECT ur = rect_of(layout, {Part::PageUp});
        const RECT dr = rect_of(layout, {Part::PageDown});
        const bool can_up = layout.page > 0;
        const bool can_dn = layout.page + 1 < layout.page_count;
        if (can_up && (g_hover.part == Part::PageUp || g_pressed.part == Part::PageUp))
            c.round({ur.left + 1, ur.top + 1, ur.right - 1, ur.bottom - 1}, px(3), g_pressed.part == Part::PageUp ? ui::kActive : ui::kHover);
        if (can_dn && (g_hover.part == Part::PageDown || g_pressed.part == Part::PageDown))
            c.round({dr.left + 1, dr.top + 1, dr.right - 1, dr.bottom - 1}, px(3), g_pressed.part == Part::PageDown ? ui::kActive : ui::kHover);
        c.symbol(0xE70E, ur, can_up ? ui::kText : ui::kBorder, 8);
        c.symbol(0xE70D, dr, can_dn ? ui::kText : ui::kBorder, 8);
    }

    if (tray::count() > tray::on_bar()) {
        RECT r = rect_of(layout, {Part::Overflow});
        if (tray::overflow_shown() || g_pressed.part == Part::Overflow) back(r, ui::kActive);
        wchar_t glyph = layout.vert_wide ? (tray::overflow_shown() ? 0xE76B : 0xE76C) : (tray::overflow_shown() ? 0xE70D : 0xE70E);
        c.symbol(glyph, r, ui::kText, 10);
    }
    for (int i = 0; i < tray::on_bar(); i++) {
        RECT r = rect_of(layout, {Part::Tray, i});
        if (g_dragging_bar && g_drag_place == Place{Part::Tray, i}) {
            c.round({r.left + px(3), r.top + px(3), r.right - px(3), r.bottom - px(3)}, px(4), ui::kHover, 65);
            continue;
        }
        int side = px(16);
        c.icon(tray::icon(i), (r.left + r.right - side) / 2, (r.top + r.bottom - side) / 2, side);
    }

    if (layout.vert_wide) status::draw_vertical_wide(c, rect_of(layout, {Part::Status}), g_hover.part == Part::Status);
    else if (layout.vert) status::draw_vertical(c, rect_of(layout, {Part::Status}), g_hover.part == Part::Status);
    else status::draw(c, rect_of(layout, {Part::Status}), g_hover.part == Part::Status, layout.status);
    if (g_lang[0]) c.text(g_lang, rect_of(layout, {Part::Lang}), ui::kText, ui::font(12), DT_CENTER);

    wchar_t time[40], date[40];
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, nullptr, nullptr, time, 40);
    RECT clock = rect_of(layout, {Part::Clock});
    if (layout.vert) {
        if (g_small) {
            c.text(time, {clock.left + px(2), clock.top, clock.right - px(2), clock.bottom}, ui::kText, ui::font(10), DT_CENTER);
        } else {
            GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, date, 40, nullptr);
            int mid = (clock.top + clock.bottom) / 2;
            c.text(time, {clock.left + px(2), clock.top + px(2), clock.right - px(2), mid}, ui::kText, ui::font(10), DT_CENTER);
            c.text(date, {clock.left + px(2), mid, clock.right - px(2), clock.bottom - px(2)}, ui::kText, ui::font(9), DT_CENTER);
        }
    } else if (g_small) {
        c.text(time, {clock.left + px(4), 0, clock.right - px(8), all.bottom}, ui::kText, ui::font(12), DT_RIGHT);
    } else {
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, nullptr, nullptr, date, 40, nullptr);
        c.text(time, {clock.left + px(4), px(4), clock.right - px(8), all.bottom / 2}, ui::kText, ui::font(12), DT_RIGHT);
        c.text(date, {clock.left + px(4), all.bottom / 2, clock.right - px(8), all.bottom - px(4)}, ui::kText, ui::font(12), DT_RIGHT);
    }
    if (tray::unread()) c.round({clock.right - px(6), clock.top + px(6), clock.right - px(1), clock.top + px(11)}, px(3), ui::kAccent);

    RECT edge = rect_of(layout, {Part::Desktop});
    const bool peek_hot = g_hover.part == Part::Desktop || !g_peeked.empty();
    if (layout.vert) {
        if (peek_hot)
            c.round({px(3), edge.top + px(2), all.right - px(3), edge.bottom - px(1)}, px(3),
                    !g_peeked.empty() ? ui::kActive : ui::kHover);
        c.fill({px(8), edge.top, all.right - px(8), edge.top + 1}, peek_hot ? ui::kText : ui::kBorder);
    } else {
        if (peek_hot)
            c.round({edge.left + px(2), px(3), edge.right - px(1), all.bottom - px(3)}, px(3),
                    !g_peeked.empty() ? ui::kActive : ui::kHover);
        c.fill({edge.left, px(8), edge.left + 1, all.bottom - px(8)}, peek_hot ? ui::kText : ui::kBorder);
    }
    if (HDC dc = GetDC(g_window)) {
        BitBlt(dc, 0, 0, all.right, all.bottom, c.dc, 0, 0, SRCCOPY);
        ReleaseDC(g_window, dc);
    }
}

// ---- tips ---------------------------------------------------------------------------------------

// No tip after a click or a change of the screen until the pointer leaves the button: with touch it rests where the finger was.
static bool g_clicked;
static DWORD g_clicked_at;

// ---- taskbar hover live preview (Windows 11 thumbnail card, supports grouped pinned windows) ----

static int preview_card_w() { return px(228); }
static int preview_card_h() { return px(162); }
static int preview_gap() { return px(6); }
static int preview_pad() { return px(6); }

static RECT preview_card_rect(int i) {
    const int cw = preview_card_w(), ch = preview_card_h(), pad = preview_pad(), gap = preview_gap();
    const int x = pad + i * (cw + gap);
    return {x, pad, x + cw, pad + ch};
}

static RECT preview_close_rect(int i) {
    RECT r = preview_card_rect(i);
    return {r.right - px(30), r.top + px(4), r.right - px(4), r.top + px(28)};
}

static void hide_preview() {
    KillTimer(g_window, kPreviewHide);
    g_preview_shown = false;
    g_preview_over = false;
    g_preview_close_hot = -1;
    g_preview_card_hot = -1;
    for (PreviewItem &it : g_preview_items) delete it.pic;
    g_preview_items.clear();
    if (g_preview) ShowWindow(g_preview, SW_HIDE);
}

static void draw_preview() {
    std::erase_if(g_preview_items, [](PreviewItem &it) {
        if (!it.window || !IsWindow(it.window)) {
            delete it.pic;
            return true;
        }
        return false;
    });
    if (!g_preview_shown || !g_preview || g_preview_items.empty()) return hide_preview();
    const int n = static_cast<int>(g_preview_items.size());
    const int cw = preview_card_w(), ch = preview_card_h(), pad = preview_pad(), gap = preview_gap();
    const int pw = pad * 2 + n * cw + (n - 1) * gap;
    const int ph = pad * 2 + ch;
    Canvas c(pw, ph);
    c.fill({0, 0, pw, ph}, ui::kPanel);

    for (int i = 0; i < n; ++i) {
        const PreviewItem &it = g_preview_items[i];
        RECT card = preview_card_rect(i);
        const bool is_act = it.window == g_active && !IsIconic(it.window);
        if (i == g_preview_card_hot) c.round(card, px(6), ui::kHover, 165);
        else if (is_act && n > 1) c.round(card, px(6), ui::kHover, 90);
        if (is_act && n > 1)
            c.round({card.left + px(20), card.bottom - px(3), card.right - px(20), card.bottom - px(1)}, px(1), ui::kAccent);

        wchar_t title[128] = L"";
        title_of(it.window, title);
        c.icon(icon_of(it.window), card.left + px(8), card.top + px(8), px(16));
        c.text(title, {card.left + px(30), card.top + px(4), card.right - px(34), card.top + px(28)}, ui::kText, ui::font(12));

        RECT xr = preview_close_rect(i);
        if (i == g_preview_close_hot) {
            c.round(xr, px(4), RGB(196, 43, 28));
            c.symbol(0xE711, xr, RGB(255, 255, 255), 10);
        } else {
            c.symbol(0xE711, xr, ui::kFaint, 10);
        }

        RECT box{card.left + px(8), card.top + px(32), card.right - px(8), card.bottom - px(8)};
        c.round(box, px(6), ui::kHover, 120);
        if (it.pic) {
            int ix = box.left + ((box.right - box.left) - it.pic->width) / 2;
            int iy = box.top + ((box.bottom - box.top) - it.pic->height) / 2;
            c.picture(*it.pic, ix, iy);
        } else {
            int side = px(36);
            c.icon(icon_of(it.window), box.left + ((box.right - box.left) - side) / 2,
                   box.top + ((box.bottom - box.top) - side) / 2, side);
        }
    }

    c.panel(px(8), ui::kBorder);
    RECT work = ui::work_area(), bar_r{};
    GetWindowRect(g_window, &bar_r);
    int x = 0, y = 0;
    if (g_side == Side::Left) {
        x = std::min<int>(work.right - pw - px(8), bar_r.right + px(8));
        y = std::clamp<int>(g_preview_anchor_y - ph / 2, work.top + px(8), std::max<int>(work.top + px(8), work.bottom - ph - px(8)));
    } else if (g_side == Side::Right) {
        x = std::max<int>(work.left + px(8), bar_r.left - pw - px(8));
        y = std::clamp<int>(g_preview_anchor_y - ph / 2, work.top + px(8), std::max<int>(work.top + px(8), work.bottom - ph - px(8)));
    } else {
        x = std::clamp<int>(g_preview_anchor_x - pw / 2, work.left + px(8), std::max<int>(work.left + px(8), work.right - pw - px(8)));
        y = g_side == Side::Top
                ? std::min<int>(work.bottom - ph - px(8), bar_r.bottom + px(8))
                : std::max<int>(work.top + px(8), bar_r.top - ph - px(8));
    }
    if (GetTickCount64() - g_preview_opened < ui::kSlideTime) {
        ui::slide_panel_to(c, g_preview, x, y, static_cast<int>(g_side), g_preview_opened);
    } else {
        KillTimer(g_preview, kPreviewSlide);
        c.show(g_preview, x, y);
    }
}

static std::vector<HWND> preview_windows_of(Place p) {
    if (p.part == Part::App) {
        const BarLayout l = compute_layout();
        if (p.index >= 0 && p.index < static_cast<int>(l.slots.size()))
            return l.slots[p.index].windows;
    }
    return {};
}

static void show_preview(const std::vector<HWND> &targets, int anchor_x, int anchor_y) {
    if (!g_preview || targets.empty()) return;
    hide_tip();
    KillTimer(g_window, kPreviewHide);
    const bool was_shown = g_preview_shown;
    for (PreviewItem &it : g_preview_items) delete it.pic;
    g_preview_items.clear();
    const int cap_w = preview_card_w() - px(16), cap_h = preview_card_h() - px(40);
    const RECT work = ui::work_area();
    const int fit = (work.right - work.left - 2 * px(8) - 2 * preview_pad() + preview_gap()) / (preview_card_w() + preview_gap());
    const size_t limit = std::min<size_t>(targets.size(), std::clamp(fit, 1, 4));
    const ULONGLONG until = GetTickCount64() + 250;
    for (size_t i = 0; i < limit; ++i) {
        if (!targets[i] || !IsWindow(targets[i])) continue;
        g_preview_items.push_back({targets[i], switcher::capture(targets[i], cap_w, cap_h, until)});
    }
    if (g_preview_items.empty()) return hide_preview();
    g_preview_anchor_x = anchor_x;
    g_preview_anchor_y = anchor_y;
    g_preview_shown = true;
    g_preview_close_hot = -1;
    g_preview_card_hot = -1;
    if (!was_shown) g_preview_opened = GetTickCount64();
    draw_preview();
    ShowWindow(g_preview, SW_SHOWNOACTIVATE);
    if (!was_shown) SetTimer(g_preview, kPreviewSlide, ui::kSlideTick, nullptr);
}

static LRESULT CALLBACK preview_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            if (wp == kPreviewSlide && g_preview_shown) draw_preview();
            return 0;
        case WM_MOUSEMOVE: {
            g_preview_over = true;
            KillTimer(g_window, kPreviewHide);
            int card_hot = -1, close_hot = -1;
            for (int i = 0; i < static_cast<int>(g_preview_items.size()); ++i) {
                RECT cr = preview_card_rect(i);
                if (!PtInRect(&cr, p)) continue;
                card_hot = i;
                RECT xr = preview_close_rect(i);
                if (PtInRect(&xr, p)) close_hot = i;
                break;
            }
            if (card_hot != g_preview_card_hot || close_hot != g_preview_close_hot) {
                g_preview_card_hot = card_hot;
                g_preview_close_hot = close_hot;
                draw_preview();
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            g_preview_over = false;
            g_preview_close_hot = -1;
            g_preview_card_hot = -1;
            if (preview_windows_of(g_hover).empty()) SetTimer(g_window, kPreviewHide, 220, nullptr);
            else draw_preview();
            return 0;
        case WM_MBUTTONUP: {
            for (int i = 0; i < static_cast<int>(g_preview_items.size()); ++i) {
                RECT cr = preview_card_rect(i);
                if (!PtInRect(&cr, p)) continue;
                HWND target = g_preview_items[i].window;
                if (target && IsWindow(target)) PostMessageW(target, WM_CLOSE, 0, 0);
                delete g_preview_items[i].pic;
                g_preview_items.erase(g_preview_items.begin() + i);
                g_preview_close_hot = -1;
                g_preview_card_hot = -1;
                if (g_preview_items.empty()) hide_preview();
                else draw_preview();
                return 0;
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            for (int i = 0; i < static_cast<int>(g_preview_items.size()); ++i) {
                RECT cr = preview_card_rect(i);
                if (!PtInRect(&cr, p)) continue;
                HWND target = g_preview_items[i].window;
                RECT xr = preview_close_rect(i);
                if (PtInRect(&xr, p)) {
                    if (target && IsWindow(target)) PostMessageW(target, WM_CLOSE, 0, 0);
                    delete g_preview_items[i].pic;
                    g_preview_items.erase(g_preview_items.begin() + i);
                    g_preview_close_hot = -1;
                    g_preview_card_hot = -1;
                    if (g_preview_items.empty()) hide_preview();
                    else draw_preview();
                } else {
                    hide_preview();
                    if (target && IsWindow(target)) bring(target);
                }
                return 0;
            }
            return 0;
        }
        case WM_CLOSE: hide_preview(); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static void show_tip_here() {
    if (g_clicked) return;
    if (std::vector<HWND> targets = preview_windows_of(g_hover); !targets.empty()) {
        const RECT at = on_screen(g_hover);
        show_preview(targets, (at.left + at.right) / 2, (at.top + at.bottom) / 2);
        return;
    }
    wchar_t text[128] = L"";
    switch (g_hover.part) {
        case Part::Start: lstrcpynW(text, ui::word(ui::Word::Start), 128); break;
        case Part::Search: lstrcpynW(text, ui::word(ui::Word::SearchHint), 128); break;
        case Part::Tasks: lstrcpynW(text, ui::word(ui::Word::TaskView), 128); break;
        case Part::App: {
            const BarLayout l = compute_layout();
            if (g_hover.index >= 0 && g_hover.index < static_cast<int>(l.slots.size())) {
                const Slot &s = l.slots[g_hover.index];
                if (s.pin_index >= 0) lstrcpynW(text, g_pinned[s.pin_index].name.c_str(), 128);
            }
            break;
        }
        case Part::Desktop: lstrcpynW(text, ui::word(ui::Word::ShowDesktop), 128); break;
        case Part::Overflow: lstrcpynW(text, ui::word(ui::Word::HiddenIcons), 128); break;
        case Part::Tray: lstrcpynW(text, tray::tip(g_hover.index), 128); break;
        case Part::Status: status::tip(text, 128); break;
        case Part::Clock: GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, nullptr, nullptr, text, 128, nullptr); break;
        default: break;
    }
    const RECT at = on_screen(g_hover);
    if (g_side == Side::Top) show_tip(text, (at.left + at.right) / 2, at.bottom);
    else if (g_side == Side::Left) show_tip(text, at.right, (at.top + at.bottom) / 2);
    else if (g_side == Side::Right) show_tip(text, at.left, (at.top + at.bottom) / 2);
    else show_tip(text, (at.left + at.right) / 2, at.top);
}

void show_tip(const wchar_t *text, int middle, int bottom) {
    if (!text[0]) return;
    HDC dc = GetDC(nullptr);
    HGDIOBJ old = SelectObject(dc, ui::font(12));
    RECT size{0, 0, px(360), 0};
    DrawTextW(dc, text, -1, &size, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    int w = size.right + px(20), h = size.bottom + px(12);
    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);
    c.text(text, {px(10), px(6), w - px(10) + 1, h}, ui::kText, ui::font(12), DT_WORDBREAK);
    c.panel(px(4), ui::kBorder);
    const int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    int x = 0, y = 0;
    if (g_side == Side::Top) {
        x = std::clamp<int>(middle - w / 2, px(4), std::max<int>(px(4), sw - w - px(4)));
        y = bottom + px(6);
        if (y + h > sh - px(4)) y = std::max<int>(px(4), bottom - h - px(6));
    } else if (g_side == Side::Left) {
        x = std::clamp<int>(middle + px(6), px(4), std::max<int>(px(4), sw - w - px(4)));
        y = std::clamp<int>(bottom - h / 2, px(4), std::max<int>(px(4), sh - h - px(4)));
    } else if (g_side == Side::Right) {
        x = std::clamp<int>(middle - w - px(6), px(4), std::max<int>(px(4), sw - w - px(4)));
        y = std::clamp<int>(bottom - h / 2, px(4), std::max<int>(px(4), sh - h - px(4)));
    } else {
        x = std::clamp<int>(middle - w / 2, px(4), std::max<int>(px(4), sw - w - px(4)));
        y = std::max<int>(px(4), bottom - h - px(6));
    }
    c.show(g_tip, x, y);
    ShowWindow(g_tip, SW_SHOWNOACTIVATE);
}

void hide_tip() { ShowWindow(g_tip, SW_HIDE); }

// ---- windows & auto-hide ------------------------------------------------------------------------

static bool g_settings_shown;
static ULONGLONG g_left_bar_at;

static bool any_popup_open() {
    return start::shown() || status::shown() || switcher::shown() ||
           tray::overflow_shown() || tray::list_shown() ||
           g_settings_shown || g_preview_shown || g_in_menu;
}

static void tell_autohide() {
    static int told = -1;
    const int mode = g_auto_hide ? (static_cast<int>(g_side) + 1) : 0;  // 0: off, 1: bottom, 2: top, 3: left, 4: right
    if (mode != told && ui::to_android(L"autohide", std::to_wstring(mode).c_str())) told = mode;
}

static RECT target_bar_rect();

static void hide_autohidden() {
    if (!g_auto_hide || !g_auto_revealed || g_auto_hiding) return;
    g_auto_hiding = true;
    g_left_bar_at = 0;
    g_auto_slide_at = GetTickCount64();
    KillTimer(g_window, kAutoHide);
    hide_tip();
    hide_preview();
    SetTimer(g_window, kAutoSlide, ui::kSlideTick, nullptr);
}

static RECT target_bar_rect() {
    const int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    const int tall = g_mouse_ui ? px(g_small ? 30 : 38) : px(g_small ? 34 : 46);
    const int thick = is_vertical_wide()
                          ? std::min<int>(g_mouse_ui ? px(g_small ? 132 : 148) : px(g_small ? 144 : 164), w / 3)
                          : (g_mouse_ui ? px(g_small ? 40 : 48) : px(g_small ? 46 : 56));
    switch (g_side) {
        case Side::Top: return {0, 0, w, tall};
        case Side::Left: return {0, 0, thick, h};
        case Side::Right: return {w - thick, 0, w, h};
        default: return {0, h - tall, w, h};
    }
}

static void step_auto_slide() {
    if (!g_auto_hide || (!g_auto_revealed && !g_auto_hiding) || !g_window) {
        KillTimer(g_window, kAutoSlide);
        return;
    }
    const RECT br = target_bar_rect();
    const float t = std::min<float>(1.0f, static_cast<float>(GetTickCount64() - g_auto_slide_at) / 160.0f);
    const float rem = 1.0f - t;
    // Ease-out for slide-in, ease-in-out for slide-out.
    const float off_frac = g_auto_hiding ? (t * t * (3.0f - 2.0f * t)) : (rem * rem * rem);
    int x = br.left, y = br.top;
    if (g_side == Side::Bottom) y = br.top + static_cast<int>(off_frac * (br.bottom - br.top));
    else if (g_side == Side::Top) y = br.top - static_cast<int>(off_frac * (br.bottom - br.top));
    else if (g_side == Side::Left) x = br.left - static_cast<int>(off_frac * (br.right - br.left));
    else x = br.left + static_cast<int>(off_frac * (br.right - br.left));
    SetWindowPos(g_window, HWND_TOPMOST, x, y, br.right - br.left, br.bottom - br.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (t >= 1.0f) {
        KillTimer(g_window, kAutoSlide);
        if (g_auto_hiding) {
            g_auto_hiding = false;
            g_auto_revealed = false;
            ShowWindow(g_window, SW_HIDE);
            if (g_sensor && !g_away && g_hiders.empty()) ShowWindow(g_sensor, SW_SHOWNOACTIVATE);
            tell_reach();
        }
    }
}

void reveal() {
    if (!g_auto_hide || g_away || !g_hiders.empty() || !g_window) return;
    const bool already = g_auto_revealed && !g_auto_hiding;
    g_auto_hiding = false;
    g_auto_revealed = true;
    g_reveal_at = GetTickCount64();
    g_left_bar_at = 0;
    if (g_sensor) ShowWindow(g_sensor, SW_HIDE);
    if (!already) {
        g_auto_slide_at = g_reveal_at;
        step_auto_slide();
        SetTimer(g_window, kAutoSlide, ui::kSlideTick, nullptr);
    } else {
        SetWindowPos(g_window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    changed();
    tell_reach();
    SetTimer(g_window, kAutoHide, 200, nullptr);
}

static void check_autohide() {
    if (!g_auto_hide || !g_auto_revealed) {
        KillTimer(g_window, kAutoHide);
        return;
    }
    if (any_popup_open()) {
        g_left_bar_at = 0;
        return;
    }
    POINT cur{};
    RECT br{};
    GetWindowRect(g_window, &br);
    const ULONGLONG now = GetTickCount64();
    if (GetCursorPos(&cur) && PtInRect(&br, cur)) {
        g_left_bar_at = 0;
        return;
    }
    if (!g_left_bar_at) g_left_bar_at = now;
    if (now - g_reveal_at >= 900 && now - g_left_bar_at >= 450) hide_autohidden();
}

// Fallback edge detection and touch-swipe-inward detection while the taskbar is auto-hidden.
static void poll_edge_swipe() {
    static bool tracking = false;
    static POINT start_pt{};
    if (!g_auto_hide || g_auto_revealed || g_away || !g_hiders.empty()) {
        tracking = false;
        return;
    }
    POINT pt{};
    if (!GetCursorPos(&pt)) return;
    const int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    const int strip = std::max(2, px(3));
    const bool at_edge =
        (g_side == Side::Bottom && pt.y >= sh - strip) ||
        (g_side == Side::Top && pt.y < strip) ||
        (g_side == Side::Left && pt.x < strip) ||
        (g_side == Side::Right && pt.x >= sw - strip);
    if (at_edge) {
        tracking = false;
        reveal();
        return;
    }
    const bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    const int zone = px(18), need = px(24);
    if (down && !tracking) {
        const bool near_edge =
            (g_side == Side::Bottom && pt.y >= sh - zone) ||
            (g_side == Side::Top && pt.y < zone) ||
            (g_side == Side::Left && pt.x < zone) ||
            (g_side == Side::Right && pt.x >= sw - zone);
        if (near_edge) {
            tracking = true;
            start_pt = pt;
        }
    } else if (down && tracking) {
        const bool swiped =
            (g_side == Side::Bottom && start_pt.y - pt.y >= need) ||
            (g_side == Side::Top && pt.y - start_pt.y >= need) ||
            (g_side == Side::Left && pt.x - start_pt.x >= need) ||
            (g_side == Side::Right && start_pt.x - pt.x >= need);
        if (swiped) {
            tracking = false;
            reveal();
        }
    } else {
        tracking = false;
    }
}

static LRESULT CALLBACK sensor_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
            reveal();
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

// Along the docked edge of the screen; maximized windows stay outside it, and off the round corners.
static void place() {
    const int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    const RECT br = target_bar_rect();
    const int strip = std::max(2, px(3));
    RECT work{g_edge, 0, w - g_edge, h}, sr{};
    switch (g_side) {
        case Side::Top:
            sr = {0, 0, w, strip};
            if (!g_auto_hide) work.top = br.bottom;
            break;
        case Side::Left:
            sr = {0, 0, strip, h};
            if (!g_auto_hide) work.left = std::max<int>(g_edge, br.right);
            break;
        case Side::Right:
            sr = {w - strip, 0, w, h};
            if (!g_auto_hide) work.right = std::min<int>(w - g_edge, br.left);
            break;
        default:  // Side::Bottom
            sr = {0, h - strip, w, h};
            if (!g_auto_hide) work.bottom = br.top;
            break;
    }
    const bool theirs = !g_hiders.empty();  // the work area is, too
    if (!theirs) SystemParametersInfoW(SPI_SETWORKAREA, 0, &work, SPIF_SENDCHANGE);
    const bool show_bar = !theirs && !g_away && (!g_auto_hide || g_auto_revealed || any_popup_open());
    SetWindowPos(g_window, HWND_TOPMOST, br.left, br.top, br.right - br.left, br.bottom - br.top,
                 SWP_NOACTIVATE | (show_bar ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    if (show_bar) draw_bar();
    if (g_sensor) {
        const bool show_sensor = !theirs && !g_away && g_auto_hide && !show_bar;
        SetWindowPos(g_sensor, HWND_TOPMOST, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top,
                     SWP_NOACTIVATE | (show_sensor ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    }
    if (g_auto_hide) {
        SetTimer(g_window, kEdgePoll, 50, nullptr);
    } else {
        g_auto_revealed = false;
        g_auto_hiding = false;
        KillTimer(g_window, kEdgePoll);
        KillTimer(g_window, kAutoHide);
        KillTimer(g_window, kAutoSlide);
    }
    tell_autohide();
}

void set_edge(int edge) { g_edge = edge; }

UINT look_message() {
    static const UINT message = RegisterWindowMessageW(L"PntLook");
    return message;
}

void bring(HWND w) {
    if (IsIconic(w)) ShowWindowAsync(w, SW_RESTORE);
    SetForegroundWindow(GetLastActivePopup(w));
    g_active = w;
    for (Button &b : g_buttons)
        if (b.window == w) b.alert = false;
    changed();
}

static void begin_peek() {
    // With touch the pointer stays where the finger was: a tap there has shown the desktop, or brought the windows back.
    if (!g_peek_enabled || g_clicked || !g_peeked.empty()) return;
    refresh();
    for (const Button &b : g_buttons)
        if (!IsIconic(b.window)) g_peeked.push_back({b.window, false});
    if (g_peeked.empty()) return;
    g_peek_active = GetForegroundWindow();
    for (const PutAway &p : g_peeked) ShowWindowAsync(p.window, SW_SHOWMINNOACTIVE);
    changed();
}

static void end_peek() {
    if (g_peeked.empty()) return;
    const std::vector<PutAway> was = std::move(g_peeked);
    g_peeked.clear();
    // One that is not minimized yet will be: it is told to come back after that. One that came back by itself stays as it is.
    for (const PutAway &p : was)
        if (IsIconic(p.window) || !p.gone) ShowWindowAsync(p.window, SW_RESTORE);
    if (IsWindow(g_peek_active)) SetForegroundWindow(g_peek_active);
    g_peek_active = nullptr;
    changed();
}

static void show_desktop() {
    if (!g_peeked.empty()) {
        g_put_away = std::move(g_peeked);
        g_peeked.clear();
        g_peek_active = nullptr;
        g_active = nullptr;
        if (g_desktop) SetForegroundWindow(g_desktop);
        changed();
        return;
    }
    refresh();
    auto asked = [](HWND w) { return std::any_of(g_put_away.begin(), g_put_away.end(), [&](const PutAway &p) { return p.window == w && !p.gone; }); };
    std::vector<PutAway> open;
    for (const Button &b : g_buttons)
        if (!IsIconic(b.window) && !asked(b.window)) open.push_back({b.window, false});
    if (!open.empty()) {
        for (const PutAway &p : open) ShowWindowAsync(p.window, SW_SHOWMINNOACTIVE);  // each at its own time: none may bring the next one to the front
        g_put_away = open;
        g_active = nullptr;
        if (g_desktop) SetForegroundWindow(g_desktop);
    } else {
        for (const PutAway &p : g_put_away)
            if (IsIconic(p.window) || !p.gone) ShowWindowAsync(p.window, SW_RESTORE);
        g_put_away.clear();
    }
    changed();
}

// The window in front, to a half of the screen or all of it.
static void snap(int key) {
    HWND w = GetForegroundWindow();
    w = w ? GetAncestor(w, GA_ROOTOWNER) : nullptr;
    if (!w || !on_taskbar(w)) return;
    LONG_PTR style = GetWindowLongPtrW(w, GWL_STYLE);
    if (key == VK_DOWN) ShowWindowAsync(w, IsZoomed(w) ? SW_RESTORE : SW_MINIMIZE);
    if (key == VK_UP && (style & WS_MAXIMIZEBOX)) ShowWindowAsync(w, SW_MAXIMIZE);
    if ((key == VK_LEFT || key == VK_RIGHT) && (style & WS_THICKFRAME)) {
        if (IsZoomed(w)) ShowWindowAsync(w, SW_RESTORE);
        RECT r = ui::work_area();
        int half = (r.right - r.left) / 2, edge = 7;  // the frame's part that cannot be seen
        SetWindowPos(w, nullptr, (key == VK_LEFT ? r.left : r.left + half) - edge, r.top, half + 2 * edge, r.bottom - r.top + edge,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
}

// ---- Taskbar settings popup (Windows 11 style, scrollable 3-section layout) ---------------------

static int g_settings_hover = -1;
static int g_settings_scroll = 0;
static bool g_settings_dragging = false, g_settings_dragged = false;
static int g_settings_drag_y = 0, g_settings_drag_scroll = 0;

static void hide_settings() {
    g_settings_shown = false;
    g_settings_hover = -1;
    g_settings_dragging = false;
    g_settings_dragged = false;
    if (g_settings) ShowWindow(g_settings, SW_HIDE);
}

static int settings_width() {
    const RECT work = ui::work_area();
    return std::min<int>(px(400), work.right - work.left - 2 * px(12));
}
static int settings_height() {
    const RECT work = ui::work_area();
    return std::min<int>(px(520), work.bottom - work.top - 2 * px(12));
}
static int settings_header_h() { return px(46); }

struct SettingHit {
    int id;
    RECT r;  // in body coordinates (0..content_h)
};

enum SettingId {
    kSetClose = 0,
    kSetSearchHide = 1, kSetSearchIcon = 2, kSetSearchBox = 3,
    kSetTaskView = 4,
    kSetEmoji = 5, kSetKeyboard = 6, kSetTouchpad = 7,
    kSetPosBottom = 8, kSetPosTop = 9, kSetPosLeft = 10, kSetPosRight = 11,
    kSetMiddle = 12, kSetSmall = 13, kSetAutoHide = 14, kSetPeek = 15, kSetStartOnBar = 16, kSetEndTask = 17,
    kSetTransparency = 18, kSetSnapLayouts = 19,
    kSetCombAlways = 20, kSetCombWhenFull = 21, kSetCombNever = 22,
};

struct SettingsLayout {
    int content_h = 0;
    std::vector<SettingHit> hits;
    int y_items = 0, y_search = 0, y_tray = 0, y_behaviors = 0, y_pos = 0, y_combine = 0;
};

static SettingsLayout settings_layout(int w) {
    SettingsLayout sl;
    const int pad = px(14), right = w - px(18);
    int y = px(10);

    // Section 1: Taskbar items
    sl.y_items = y;
    y += px(22);
    sl.y_search = y;
    y += px(22);
    const int seg_gap = px(6), seg_w = (right - pad - 2 * seg_gap) / 3, seg_h = px(30);
    for (int i = 0; i < 3; ++i)
        sl.hits.push_back({kSetSearchHide + i, {pad + i * (seg_w + seg_gap), y, pad + i * (seg_w + seg_gap) + seg_w, y + seg_h}});
    y += seg_h + px(8);
    const int row_h = px(g_mouse_ui ? 30 : 38), row_step = row_h + px(2);
    sl.hits.push_back({kSetTaskView, {pad, y, right, y + row_h}});
    y += row_step + px(6);

    // Section 2: Taskbar behaviors
    sl.y_behaviors = y;
    y += px(24);
    sl.y_pos = y;
    y += px(22);
    const int card_gap = px(8), card_w = (right - pad - 3 * card_gap) / 4, card_h = px(g_mouse_ui ? 58 : 66);
    for (int i = 0; i < 4; ++i)
        sl.hits.push_back({kSetPosBottom + i, {pad + i * (card_w + card_gap), y, pad + i * (card_w + card_gap) + card_w, y + card_h}});
    y += card_h + px(10);

    for (int id : {kSetMiddle, kSetSmall, kSetAutoHide, kSetPeek, kSetStartOnBar, kSetEndTask}) {
        sl.hits.push_back({id, {pad, y, right, y + row_h}});
        y += row_step;
    }

    y += px(4);
    sl.y_combine = y;
    y += px(24);
    for (int i = 0; i < 3; ++i) {
        sl.hits.push_back({kSetCombAlways + i, {pad, y, right, y + px(32)}});
        y += px(34);
    }
    sl.content_h = y + px(10);
    return sl;
}

static RECT settings_close_rect(int w) {
    return {w - px(42), px(8), w - px(10), px(38)};
}

static void draw_toggle(Canvas &c, RECT r, bool on) {
    const int tw = px(38), th = px(20);
    RECT pill{r.right - px(10) - tw, (r.top + r.bottom - th) / 2, r.right - px(10), (r.top + r.bottom + th) / 2};
    c.round(pill, th / 2, on ? ui::kAccent : ui::kBorder);
    int ks = th - px(6);
    int kx = on ? (pill.right - px(3) - ks) : (pill.left + px(3));
    int ky = pill.top + px(3);
    c.round({kx, ky, kx + ks, ky + ks}, ks / 2, on ? RGB(255, 255, 255) : ui::kText);
}

static void draw_position_card(Canvas &c, RECT r, int pos, bool sel, bool hover) {
    c.round(r, px(6), sel ? ui::kActive : (hover ? ui::kHover : ui::kField));
    RECT scr{r.left + px(8), r.top + px(7), r.right - px(8), r.bottom - px(22)};
    c.round(scr, px(4), sel ? ui::kAccent : ui::kBorder);
    RECT inner{scr.left + px(2), scr.top + px(2), scr.right - px(2), scr.bottom - px(2)};
    c.round(inner, px(3), ui::kBar);
    const int bar_t = std::max<int>(px(5), (inner.bottom - inner.top) / 4);
    const int bar_w = std::max<int>(px(7), (inner.right - inner.left) / 5);
    RECT strip{};
    if (pos == 0) strip = {inner.left, inner.bottom - bar_t, inner.right, inner.bottom};
    else if (pos == 1) strip = {inner.left, inner.top, inner.right, inner.top + bar_t};
    else if (pos == 2) strip = {inner.left, inner.top, inner.left + bar_w, inner.bottom};
    else strip = {inner.right - bar_w, inner.top, inner.right, inner.bottom};
    c.fill(strip, sel ? ui::kAccent : ui::kFaint);

    static const Text kPosLabels[4] = {Text::PosBottom, Text::PosTop, Text::PosLeft, Text::PosRight};
    c.text(text_of(kPosLabels[pos]), {r.left + px(2), r.bottom - px(20), r.right - px(2), r.bottom - px(2)},
           sel ? ui::kAccent : ui::kText, ui::font(10, sel), DT_CENTER);
}

static void draw_settings() {
    if (!g_settings_shown || !g_settings) return;
    const int w = settings_width(), h = settings_height(), hh = settings_header_h(), body_h = std::max(1, h - hh);
    const SettingsLayout sl = settings_layout(w);
    const int max_scroll = std::max(0, sl.content_h - body_h);
    g_settings_scroll = std::clamp(g_settings_scroll, 0, max_scroll);

    Canvas body(w, std::max(body_h, sl.content_h));
    body.fill({0, 0, w, std::max(body_h, sl.content_h)}, ui::kPanel);

    auto find_rect = [&](int id) -> RECT {
        for (const SettingHit &hit : sl.hits)
            if (hit.id == id) return hit.r;
        return {};
    };

    // Section 1: Taskbar items
    body.text(text_of(Text::TaskbarItems), {px(16), sl.y_items, w - px(16), sl.y_items + px(20)}, ui::kFaint, ui::font(11, true));
    body.text(text_of(Text::SearchMode), {px(16), sl.y_search, w - px(16), sl.y_search + px(20)}, ui::kText, ui::font(12));
    static const Text kSearchLabels[3] = {Text::SearchHide, Text::SearchIconOnly, Text::SearchBox};
    for (int i = 0; i < 3; ++i) {
        const int id = kSetSearchHide + i;
        RECT rr = find_rect(id);
        const bool sel = g_search_mode == i;
        body.round(rr, px(6), sel ? ui::kAccent : (g_settings_hover == id ? ui::kHover : ui::kField));
        body.text(text_of(kSearchLabels[i]), {rr.left + px(4), rr.top, rr.right - px(4), rr.bottom},
                  sel ? RGB(255, 255, 255) : ui::kText, ui::font(11, sel), DT_CENTER);
    }

    auto draw_toggle_row = [&](int id, wchar_t sym, const wchar_t *label, bool on) {
        RECT rr = find_rect(id);
        if (g_settings_hover == id) body.round(rr, px(6), ui::kHover);
        int tx = rr.left + px(10);
        if (sym) {
            body.symbol(sym, {rr.left + px(6), rr.top, rr.left + px(30), rr.bottom}, on ? ui::kAccent : ui::kFaint, 13);
            tx = rr.left + px(34);
        }
        body.text(label, {tx, rr.top, rr.right - px(58), rr.bottom}, ui::kText, ui::font(12));
        draw_toggle(body, rr, on);
    };

    draw_toggle_row(kSetTaskView, 0xE7C4, text_of(Text::ShowTaskView), g_show_tasks);

    // Section 2: Taskbar behaviors
    body.fill({px(14), sl.y_behaviors - px(4), w - px(18), sl.y_behaviors - px(3)}, ui::kBorder);
    body.text(text_of(Text::TaskbarBehaviors), {px(16), sl.y_behaviors, w - px(16), sl.y_behaviors + px(20)}, ui::kFaint, ui::font(11, true));
    body.text(text_of(Text::TaskbarPosition), {px(16), sl.y_pos, w - px(16), sl.y_pos + px(20)}, ui::kText, ui::font(12));
    for (int i = 0; i < 4; ++i) {
        const int id = kSetPosBottom + i;
        draw_position_card(body, find_rect(id), i, static_cast<int>(g_side) == i, g_settings_hover == id);
    }

    draw_toggle_row(kSetMiddle, 0, text_of(Text::Middle), g_middle);
    draw_toggle_row(kSetSmall, 0, text_of(Text::SmallTaskbar), g_small);
    draw_toggle_row(kSetAutoHide, 0, text_of(Text::AutoHideTaskbar), g_auto_hide);
    draw_toggle_row(kSetPeek, 0, text_of(Text::PeekDesktop), g_peek_enabled);
    draw_toggle_row(kSetStartOnBar, 0, text_of(Text::StartOnBar), g_start_on_bar);
    draw_toggle_row(kSetEndTask, 0, text_of(Text::ShowEndTask), g_end_task);

    // Combine taskbar buttons
    body.fill({px(14), sl.y_combine - px(4), w - px(18), sl.y_combine - px(3)}, ui::kBorder);
    body.text(text_of(Text::CombineButtons), {px(16), sl.y_combine, w - px(16), sl.y_combine + px(20)}, ui::kFaint, ui::font(11, true));
    static const Text kCombLabels[3] = {Text::CombineAlways, Text::CombineWhenFull, Text::CombineNever};
    for (int i = 0; i < 3; ++i) {
        const int id = kSetCombAlways + i;
        RECT rr = find_rect(id);
        const bool sel = static_cast<int>(g_combine) == i;
        if (g_settings_hover == id) body.round(rr, px(6), ui::kHover);
        else if (sel) body.round(rr, px(6), ui::kActive, 140);
        int dot = px(14), dx = rr.left + px(10), dy = (rr.top + rr.bottom - dot) / 2;
        body.round({dx, dy, dx + dot, dy + dot}, dot / 2, sel ? ui::kAccent : ui::kBorder);
        if (sel) {
            int in = px(6), ix = dx + (dot - in) / 2, iy = dy + (dot - in) / 2;
            body.round({ix, iy, ix + in, iy + in}, in / 2, RGB(255, 255, 255));
        } else {
            int in = dot - px(4), ix = dx + px(2), iy = dy + px(2);
            body.round({ix, iy, ix + in, iy + in}, in / 2, ui::kPanel);
        }
        body.text(text_of(kCombLabels[i]), {dx + dot + px(10), rr.top, rr.right - px(10), rr.bottom}, ui::kText, ui::font(12, sel));
    }

    // Compose header + scrolled viewport + scrollbar
    Canvas c(w, h);
    c.fill({0, 0, w, h}, ui::kPanel);
    BitBlt(c.dc, 0, hh, w, body_h, body.dc, 0, g_settings_scroll, SRCCOPY);

    c.fill({0, 0, w, hh}, ui::kPanel);
    c.symbol(0xE713, {px(14), px(8), px(40), px(38)}, ui::kAccent, 14);
    c.text(text_of(Text::TaskbarSettings), {px(44), px(8), w - px(46), px(38)}, ui::kText, ui::font(14, true));
    RECT xr = settings_close_rect(w);
    if (g_settings_hover == kSetClose) c.round(xr, px(6), ui::kHover);
    c.symbol(0xE711, xr, ui::kText, 11);
    c.fill({0, hh - 1, w, hh}, ui::kBorder);

    if (max_scroll > 0) {
        const int track = body_h - px(12);
        const int thumb_h = std::max(px(28), MulDiv(track, body_h, sl.content_h));
        const int thumb_y = hh + px(6) + MulDiv(track - thumb_h, g_settings_scroll, max_scroll);
        c.round({w - px(7), thumb_y, w - px(3), thumb_y + thumb_h}, px(2), ui::kBorder);
    }

    c.panel(px(8), ui::kBorder);
    RECT work = ui::work_area();
    int x = (work.left + work.right - w) / 2;
    int y = (work.top + work.bottom - h) / 2;
    if (g_side == Side::Bottom) y = std::max<int>(work.top + px(8), work.bottom - h - px(12));
    else if (g_side == Side::Top) y = std::min<int>(work.bottom - h - px(8), work.top + px(12));
    if (GetTickCount64() - g_settings_opened < ui::kSlideTime) {
        ui::slide_panel_to(c, g_settings, x, y, static_cast<int>(g_side), g_settings_opened);
    } else {
        KillTimer(g_settings, kSettingsSlide);
        c.show(g_settings, x, y);
    }
}

static void show_settings() {
    if (!g_settings) return;
    hide_preview();
    g_settings_shown = true;
    g_settings_opened = GetTickCount64();
    g_settings_hover = -1;
    g_settings_scroll = 0;
    draw_settings();
    ShowWindow(g_settings, SW_SHOW);
    SetForegroundWindow(g_settings);
    SetTimer(g_settings, kSettingsSlide, ui::kSlideTick, nullptr);
}

void open_settings() { show_settings(); }

static int settings_hit(POINT p) {
    const int w = settings_width(), hh = settings_header_h();
    RECT xr = settings_close_rect(w);
    if (PtInRect(&xr, p)) return kSetClose;
    if (p.y < hh) return -1;
    POINT bp{p.x, p.y - hh + g_settings_scroll};
    const SettingsLayout sl = settings_layout(w);
    for (const SettingHit &hit : sl.hits)
        if (PtInRect(&hit.r, bp)) return hit.id;
    return -1;
}

static void apply_setting(int id) {
    auto write_dw = [](const wchar_t *key, const wchar_t *name, DWORD v) {
        RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_DWORD, &v, sizeof v);
    };
    if (id == kSetClose) return hide_settings();
    if (id >= kSetSearchHide && id <= kSetSearchBox) {
        write_dw(kSearchKey, kSearchMode, static_cast<DWORD>(id - kSetSearchHide));
        read_align();
        changed();
        tell_reach();
        return draw_settings();
    }
    if (id == kSetTaskView) {
        write_dw(kAdvanced, kShowTaskView, !g_show_tasks);
        read_align();
        changed();
        tell_reach();
        return draw_settings();
    }
    if (id >= kSetPosBottom && id <= kSetPosRight) {
        write_dw(ui::kKey, kPosition, static_cast<DWORD>(id - kSetPosBottom));
        read_align();
        place();
        fit_popups();
        changed();
        tell_reach();
        return draw_settings();
    }
    if (id == kSetMiddle) {
        write_dw(kAdvanced, kAlign, !g_middle);
        read_align();
        changed();
        tell_reach();
        return draw_settings();
    }
    if (id == kSetSmall) {
        write_dw(kAdvanced, kSmall, !g_small);
        read_align();
        place();
        fit_popups();
        changed();
        tell_reach();
        return draw_settings();
    }
    if (id == kSetAutoHide) {
        write_dw(ui::kKey, kAutoHideVal, !g_auto_hide);
        read_align();
        g_auto_revealed = g_auto_hide;
        place();
        fit_popups();
        changed();
        tell_reach();
        if (g_auto_hide) SetTimer(g_window, kAutoHide, 200, nullptr);
        return draw_settings();
    }
    if (id == kSetPeek) {
        write_dw(kAdvanced, kNoPeek, g_peek_enabled ? 1 : 0);
        read_align();
        if (!g_peek_enabled) end_peek();
        return draw_settings();
    }
    if (id == kSetStartOnBar) {
        write_dw(ui::kKey, kStartOnBar, !g_start_on_bar);
        read_align();
        start::fit();
        return draw_settings();
    }
    if (id == kSetEndTask) {
        write_dw(kDevSettings, kEndTaskVal, !g_end_task);
        read_align();
        return draw_settings();
    }
    if (id >= kSetCombAlways && id <= kSetCombNever) {
        write_dw(kAdvanced, kGlom, static_cast<DWORD>(id - kSetCombAlways));
        read_align();
        hide_preview();
        place();
        fit_popups();
        changed();
        return draw_settings();
    }
}

static LRESULT CALLBACK settings_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case WM_TIMER:
            if (wp == kSettingsSlide && g_settings_shown) draw_settings();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_settings_shown) hide_settings();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) hide_settings();
            return 0;
        case WM_MOUSEWHEEL: {
            const int body_h = std::max(1, settings_height() - settings_header_h());
            const int max_s = std::max(0, settings_layout(settings_width()).content_h - body_h);
            g_settings_scroll = std::clamp(g_settings_scroll - GET_WHEEL_DELTA_WPARAM(wp) / 3, 0, max_s);
            draw_settings();
            return 0;
        }
        case WM_LBUTTONDOWN:
            if (p.y >= settings_header_h()) {
                g_settings_dragging = true;
                g_settings_dragged = false;
                g_settings_drag_y = p.y;
                g_settings_drag_scroll = g_settings_scroll;
                SetCapture(w);
            }
            return 0;
        case WM_MOUSEMOVE: {
            if (g_settings_dragging) {
                const int dy = g_settings_drag_y - p.y;
                if (std::abs(dy) > px(6)) g_settings_dragged = true;
                if (g_settings_dragged) {
                    const int body_h = std::max(1, settings_height() - settings_header_h());
                    const int max_s = std::max(0, settings_layout(settings_width()).content_h - body_h);
                    const int next = std::clamp(g_settings_drag_scroll + dy, 0, max_s);
                    if (next != g_settings_scroll) {
                        g_settings_scroll = next;
                        draw_settings();
                    }
                    return 0;
                }
            }
            const int hov = settings_hit(p);
            if (hov != g_settings_hover) {
                g_settings_hover = hov;
                draw_settings();
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (!g_settings_dragging && g_settings_hover != -1) {
                g_settings_hover = -1;
                draw_settings();
            }
            return 0;
        case WM_LBUTTONUP: {
            const bool dragged = g_settings_dragged;
            if (g_settings_dragging) {
                g_settings_dragging = false;
                g_settings_dragged = false;
                ReleaseCapture();
            }
            if (!dragged) {
                const int id = settings_hit(p);
                if (id >= 0) apply_setting(id);
            }
            return 0;
        }
        case WM_CLOSE: hide_settings(); return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

// ---- Windows 11 Fluent context menu with icons --------------------------------------------------

struct MenuEntry {
    UINT id = 0;  // 0 = separator
    wchar_t glyph = 0;
    HICON icon = nullptr;
    std::wstring text;
    bool danger = false;
    bool checked = false;
};

static std::vector<MenuEntry> g_menu_items;
static std::vector<RECT> g_menu_rects;
static int g_menu_w, g_menu_h, g_menu_x, g_menu_y, g_menu_hover = -1;
static UINT g_menu_result = 0;
static bool g_menu_open = false;
static ULONGLONG g_menu_opened = 0;

static void close_fluent_menu() {
    if (!g_menu_open) return;
    g_menu_open = false;
    g_in_menu = false;
    if (g_menu) {
        KillTimer(g_menu, kMenuSlide);
        ShowWindow(g_menu, SW_HIDE);
    }
}

static void draw_fluent_menu() {
    if (!g_menu_open || !g_menu || g_menu_w <= 0 || g_menu_h <= 0) return;
    Canvas c(g_menu_w, g_menu_h);
    c.fill({0, 0, g_menu_w, g_menu_h}, ui::kPanel);

    for (size_t i = 0; i < g_menu_items.size(); ++i) {
        const MenuEntry &it = g_menu_items[i];
        const RECT r = g_menu_rects[i];
        if (it.id == 0) {
            const int sy = (r.top + r.bottom) / 2;
            c.fill({px(10), sy, g_menu_w - px(10), sy + 1}, ui::kBorder);
            continue;
        }
        const bool hot = static_cast<int>(i) == g_menu_hover;
        if (hot) {
            c.round(r, px(6), it.danger ? RGB(196, 43, 28) : ui::kHover);
        } else if (it.checked) {
            c.round(r, px(6), ui::kActive, 120);
        }
        const COLORREF fg = (hot && it.danger) ? RGB(255, 255, 255) : (it.danger ? RGB(239, 96, 96) : ui::kText);
        const RECT ir{r.left + px(8), r.top, r.left + px(34), r.bottom};
        if (it.icon) {
            const int side = px(16);
            c.icon(it.icon, (ir.left + ir.right - side) / 2, (ir.top + ir.bottom - side) / 2, side);
        } else if (it.glyph) {
            c.symbol(it.glyph, ir, (it.checked && !hot) ? ui::kAccent : fg, 14);
        }
        c.text(it.text.c_str(), {r.left + px(40), r.top, r.right - px(12), r.bottom}, fg, ui::font(12, it.checked));
    }

    c.panel(px(8), ui::kBorder);
    if (GetTickCount64() - g_menu_opened < ui::kSlideTime) {
        ui::slide_panel_to(c, g_menu, g_menu_x, g_menu_y, static_cast<int>(g_side), g_menu_opened);
    } else {
        KillTimer(g_menu, kMenuSlide);
        c.show(g_menu, g_menu_x, g_menu_y);
    }
}

static LRESULT CALLBACK menu_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    const POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case WM_TIMER:
            if (wp == kMenuSlide && g_menu_open) draw_fluent_menu();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && g_menu_open) close_fluent_menu();
            return 0;
        case WM_CANCELMODE:
        case WM_CLOSE:
            close_fluent_menu();
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                close_fluent_menu();
                return 0;
            }
            if (wp == VK_DOWN || wp == VK_UP) {
                const int n = static_cast<int>(g_menu_items.size());
                const int step = wp == VK_DOWN ? 1 : -1;
                int cur = g_menu_hover;
                for (int tries = 0; tries < n; ++tries) {
                    cur = (cur + step + n) % n;
                    if (g_menu_items[cur].id != 0) {
                        g_menu_hover = cur;
                        draw_fluent_menu();
                        break;
                    }
                }
                return 0;
            }
            if (wp == VK_RETURN && g_menu_hover >= 0 && g_menu_hover < static_cast<int>(g_menu_items.size()) && g_menu_items[g_menu_hover].id) {
                g_menu_result = g_menu_items[g_menu_hover].id;
                close_fluent_menu();
                return 0;
            }
            return 0;
        case WM_MOUSEMOVE: {
            int hov = -1;
            for (size_t i = 0; i < g_menu_items.size(); ++i) {
                if (g_menu_items[i].id && PtInRect(&g_menu_rects[i], p)) { hov = static_cast<int>(i); break; }
            }
            if (hov != g_menu_hover) {
                g_menu_hover = hov;
                draw_fluent_menu();
            }
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, w, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_menu_hover != -1) {
                g_menu_hover = -1;
                draw_fluent_menu();
            }
            return 0;
        case WM_LBUTTONUP: {
            for (size_t i = 0; i < g_menu_items.size(); ++i) {
                if (g_menu_items[i].id && PtInRect(&g_menu_rects[i], p)) {
                    g_menu_result = g_menu_items[i].id;
                    close_fluent_menu();
                    return 0;
                }
            }
            return 0;
        }
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static UINT show_fluent_menu(std::vector<MenuEntry> items, POINT at) {
    if (!g_menu || items.empty() || g_menu_open) return 0;
    hide_tip();
    hide_preview();

    // Measure widest label so every string fits cleanly without clipping.
    int text_w = px(130);
    if (HDC dc = GetDC(nullptr)) {
        HGDIOBJ old = SelectObject(dc, ui::font(12, true));
        for (const MenuEntry &it : items) {
            if (!it.id) continue;
            SIZE sz{};
            GetTextExtentPoint32W(dc, it.text.c_str(), static_cast<int>(it.text.size()), &sz);
            text_w = std::max<int>(text_w, sz.cx);
        }
        SelectObject(dc, old);
        ReleaseDC(nullptr, dc);
    }

    const int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    const int pad = px(6);
    int row_h = px(g_mouse_ui ? 30 : 38), sep_h = px(g_mouse_ui ? 8 : 10), row_gap = px(2);
    auto calc_h = [&](int rh, int sh0, int rg) {
        int h = pad * 2 - rg;
        for (const MenuEntry &it : items) h += it.id == 0 ? sh0 : (rh + rg);
        return h;
    };
    if (calc_h(row_h, sep_h, row_gap) > sh - px(56)) {
        row_h = px(24);
        sep_h = px(6);
        row_gap = px(1);
    }
    g_menu_w = std::clamp<int>(text_w + px(64), px(196), px(310));
    g_menu_rects.clear();
    int y = pad;
    for (const MenuEntry &it : items) {
        if (it.id == 0) {
            g_menu_rects.push_back({pad, y, g_menu_w - pad, y + sep_h});
            y += sep_h;
        } else {
            g_menu_rects.push_back({pad, y, g_menu_w - pad, y + row_h});
            y += row_h + row_gap;
        }
    }
    g_menu_h = y + pad - row_gap;

    const RECT bar_r = [&] { RECT r{}; GetWindowRect(g_window, &r); return r; }();
    int x = at.x, my = at.y;
    if (g_side == Side::Bottom) {
        my = std::min<int>(at.y, bar_r.top) - g_menu_h - px(6);
        x = at.x - px(12);
    } else if (g_side == Side::Top) {
        my = std::max<int>(at.y, bar_r.bottom) + px(6);
        x = at.x - px(12);
    } else if (g_side == Side::Left) {
        x = bar_r.right + px(6);
        my = at.y - g_menu_h / 2;
    } else {
        x = bar_r.left - g_menu_w - px(6);
        my = at.y - g_menu_h / 2;
    }
    g_menu_x = std::clamp<int>(x, px(6), std::max<int>(px(6), sw - g_menu_w - px(6)));
    g_menu_y = std::clamp<int>(my, px(6), std::max<int>(px(6), sh - g_menu_h - px(6)));

    g_menu_items = std::move(items);
    g_menu_hover = -1;
    g_menu_result = 0;
    g_menu_open = true;
    g_in_menu = true;
    g_menu_opened = GetTickCount64();

    draw_fluent_menu();
    ShowWindow(g_menu, SW_SHOW);
    SetForegroundWindow(g_menu);
    SetTimer(g_menu, kMenuSlide, ui::kSlideTick, nullptr);

    MSG msg;
    while (g_menu_open && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    close_fluent_menu();
    g_menu_items.clear();
    g_menu_rects.clear();
    return g_menu_result;
}

// ---- commands -----------------------------------------------------------------------------------

static void explorer() { ui::open(L"explorer.exe", L"C:\\"); }

static void hide_bar_drag() {
    if (g_bar_drag) ShowWindow(g_bar_drag, SW_HIDE);
}

static void draw_bar_drag(const BarLayout &layout, POINT screen_pt) {
    if (!g_bar_drag || !g_dragging_bar) return;
    if (g_drag_place.part == Part::App && g_drag_place.index >= 0 && g_drag_place.index < static_cast<int>(layout.slots.size())) {
        const Slot &s = layout.slots[g_drag_place.index];
        HICON ic = (s.pin_index >= 0 && g_pinned[s.pin_index].icon) ? g_pinned[s.pin_index].icon
                   : (!s.windows.empty() ? icon_of(s.windows[0]) : nullptr);
        const bool show_label = (layout.vert_wide || (!layout.vert && s.expanded && !s.windows.empty()));
        if (show_label) {
            const int w = px(142), h = px(36), side = px(16);
            Canvas c(w, h);
            c.fill({0, 0, w, h}, ui::kPanel);
            c.icon(ic, px(10), (h - side) / 2, side);
            wchar_t title[128] = L"";
            if (!s.windows.empty()) title_of(s.windows[0], title);
            else if (s.pin_index >= 0) lstrcpynW(title, g_pinned[s.pin_index].name.c_str(), 128);
            c.text(title, {px(32), 0, w - px(8), h}, ui::kText, ui::font(12));
            c.panel(px(8), ui::kBorder);
            c.show(g_bar_drag, screen_pt.x - w / 2, screen_pt.y - h / 2, 215);
        } else {
            const int sz = px(44), side = px(22);
            Canvas c(sz, sz);
            c.fill({0, 0, sz, sz}, ui::kPanel);
            c.icon(ic, (sz - side) / 2, (sz - side) / 2, side);
            c.panel(px(8), ui::kBorder);
            c.show(g_bar_drag, screen_pt.x - sz / 2, screen_pt.y - sz / 2, 215);
        }
        SetWindowPos(g_bar_drag, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else if (g_drag_place.part == Part::Tray && g_drag_place.index >= 0 && g_drag_place.index < tray::on_bar()) {
        const int sz = px(36), side = px(18);
        Canvas c(sz, sz);
        c.fill({0, 0, sz, sz}, ui::kPanel);
        c.icon(tray::icon(g_drag_place.index), (sz - side) / 2, (sz - side) / 2, side);
        c.panel(px(8), ui::kBorder);
        c.show(g_bar_drag, screen_pt.x - sz / 2, screen_pt.y - sz / 2, 215);
        SetWindowPos(g_bar_drag, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

static void menu(POINT at) {
    enum { kExplorer = 1, kTasks, kRun, kSettings };
    std::vector<MenuEntry> items = {
        {kExplorer, 0xE838, nullptr, ui::word(ui::Word::FileExplorer)},
        {kTasks,    0xE9D9, nullptr, ui::word(ui::Word::TaskManager)},
        {kRun,      0xE756, nullptr, ui::word(ui::Word::Run)},
        {0},
        {kSettings, 0xE713, nullptr, text_of(Text::TaskbarSettings)},
    };
    switch (show_fluent_menu(std::move(items), at)) {
        case kExplorer: explorer(); break;
        case kTasks: ui::open(L"taskmgr.exe"); break;
        case kRun: ui::run_dialog(g_window); break;
        case kSettings: show_settings(); break;
    }
}

static void end_task_windows(const std::vector<HWND> &windows) {
    std::vector<DWORD> pids;
    const DWORD self = GetCurrentProcessId();
    for (HWND rw : windows) {
        if (!IsWindow(rw)) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(rw, &pid);
        if (pid && pid != self && std::find(pids.begin(), pids.end(), pid) == pids.end()) pids.push_back(pid);
    }
    for (DWORD pid : pids) {
        if (HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
            TerminateProcess(h, 1);
            CloseHandle(h);
        }
    }
    refresh();
    changed();
}

static void slot_menu(int index, POINT at) {
    const BarLayout l = compute_layout();
    if (index < 0 || index >= static_cast<int>(l.slots.size())) return;
    const Slot s = l.slots[index];
    const int desks = switcher::desktop_count(), cur_desk = switcher::current_desktop();

    std::wstring path, label, exe;
    HICON app_icon = nullptr;
    if (s.pin_index >= 0 && s.pin_index < static_cast<int>(g_pinned.size())) {
        path = g_pinned[s.pin_index].path;
        label = g_pinned[s.pin_index].name;
        app_icon = g_pinned[s.pin_index].icon;
    } else if (!s.windows.empty()) {
        for (const Button &b : g_buttons)
            if (b.window == s.windows[0]) { exe = b.exe; break; }
        if (exe.empty()) exe = exe_of_window(s.windows[0]);
        path = exe;
        label = !exe.empty() ? label_of_path(exe, exe) : L"";
        app_icon = icon_of(s.windows[0]);
    }
    const bool pinned = s.pin_index >= 0 || (!path.empty() && is_pinned(path, path));

    enum { kOpen = 1, kPin = 2, kClose = 3, kEndTask = 4, kMoveBase = 100 };
    std::vector<MenuEntry> items;
    if (!path.empty() && !label.empty()) {
        items.push_back({kOpen, 0xE8A7, app_icon, label});
        items.push_back({0});
    }
    if (!path.empty()) {
        items.push_back({kPin, static_cast<wchar_t>(pinned ? 0xE77A : 0xE718), nullptr,
                         text_of(pinned ? Text::UnpinFromTaskbar : Text::PinToTaskbar)});
    }
    if (!s.windows.empty()) {
        if (desks > 1) {
            if (!items.empty()) items.push_back({0});
            for (int d = 0; d < desks; ++d) {
                if (d == cur_desk) continue;
                wchar_t mlabel[64];
                wsprintfW(mlabel, L"%s %d", text_of(Text::MoveToDesktop), switcher::desktop_number(d));
                items.push_back({static_cast<UINT>(kMoveBase + d), 0xE7C4, nullptr, mlabel});
            }
        }
        if (!items.empty()) items.push_back({0});
        items.push_back({kClose, 0xE711, nullptr, text_of(Text::CloseWindow)});
        if (g_end_task) items.push_back({kEndTask, 0xEA39, nullptr, text_of(Text::EndTask), true});
    }
    const UINT command = show_fluent_menu(std::move(items), at);
    if (command == kOpen && !path.empty()) {
        ui::open(path.c_str());
    } else if (command == kPin && !path.empty()) {
        toggle_pin(path, label, s.pin_index >= 0 ? L"" : path);
    } else if (command >= kMoveBase && command < static_cast<UINT>(kMoveBase + desks)) {
        for (HWND rw : s.windows) switcher::move_window_to_desktop(rw, static_cast<int>(command - kMoveBase));
    } else if (command == kClose) {
        for (HWND rw : s.windows)
            if (IsWindow(rw)) PostMessageW(rw, WM_CLOSE, 0, 0);
    } else if (command == kEndTask) {
        end_task_windows(s.windows);
    }
}

static void middle_click_slot(int index) {
    const BarLayout l = compute_layout();
    if (index < 0 || index >= static_cast<int>(l.slots.size())) return;
    const Slot &s = l.slots[index];
    std::wstring path;
    if (s.pin_index >= 0 && s.pin_index < static_cast<int>(g_pinned.size())) {
        path = g_pinned[s.pin_index].path;
    } else if (!s.windows.empty()) {
        for (const Button &b : g_buttons)
            if (b.window == s.windows[0]) { path = b.exe; break; }
        if (path.empty()) path = exe_of_window(s.windows[0]);
    }
    if (!path.empty()) {
        ui::open(path.c_str());
        if (g_auto_hide && !any_popup_open()) hide_autohidden();
    }
}

// The languages of the session, the one in front checked; the chosen one goes to the window in front, or to the shell when there is none.
static void language_menu(POINT at) {
    const int n = GetKeyboardLayoutList(0, nullptr);
    if (n <= 0) return;
    std::vector<HKL> all(static_cast<size_t>(n)), list;
    if (GetKeyboardLayoutList(n, all.data()) != n) return;
    for (HKL h : all)  // two layouts of the same handle are one to pick
        if (std::find(list.begin(), list.end(), h) == list.end()) list.push_back(h);
    HWND target = front_window();
    const HKL cur = GetKeyboardLayout(target ? GetWindowThreadProcessId(target, nullptr) : 0);
    std::vector<MenuEntry> items;
    for (size_t i = 0; i < list.size(); i++) {
        wchar_t name[128] = L"";
        const LCID lcid = MAKELCID(static_cast<LANGID>(LOWORD(list[i])), SORT_DEFAULT);
        if (!GetLocaleInfoW(lcid, LOCALE_SLOCALIZEDDISPLAYNAME, name, 128) && !GetLocaleInfoW(lcid, LOCALE_SLANGUAGE, name, 128)) {
            wchar_t code[8] = L"";
            if (GetLocaleInfoW(lcid, LOCALE_SISO639LANGNAME, code, 8))
                for (wchar_t *c = code; *c; ++c)
                    if (*c >= 'a' && *c <= 'z') *c -= 32;
            lstrcpynW(name, code, 128);
        }
        const bool active = list[i] == cur;
        items.push_back({100 + static_cast<UINT>(i), static_cast<wchar_t>(active ? 0xE73E : 0xF2B7), nullptr, name, false, active});
    }
    const UINT command = show_fluent_menu(std::move(items), at);
    if (command >= 100 && command < 100 + list.size()) {
        const HKL pick = list[command - 100];
        if (target) PostMessageW(target, 0x0050 /*WM_INPUTLANGCHANGEREQUEST*/, 0, reinterpret_cast<LPARAM>(pick));
        else ActivateKeyboardLayout(pick, 0);
        changed();
    }
}

static void start_menu(POINT at) {
    enum {
        kApps = 1, kPower, kSystem, kDevMgmt, kNet, kDisk, kPowerShell, kCmd,
        kTasks, kSettings, kExplorer, kSearch, kRun, kRestart, kShutDown, kDesktop
    };
    std::vector<MenuEntry> items = {
        {kApps,       0xE71D, nullptr, L"Installed apps"},
        {kPower,      0xE945, nullptr, L"Power Options"},
        {kSystem,     0xE770, nullptr, L"System"},
        {kDevMgmt,    0xE7F8, nullptr, L"Device Manager"},
        {kNet,        0xE839, nullptr, L"Network Connections"},
        {kDisk,       0xEDA2, nullptr, L"Disk Management"},
        {kPowerShell, 0xE756, nullptr, L"Windows PowerShell"},
        {kCmd,        0xE756, nullptr, L"Command Prompt"},
        {0},
        {kTasks,      0xE9D9, nullptr, ui::word(ui::Word::TaskManager)},
        {kSettings,   0xE713, nullptr, L"Settings"},
        {kExplorer,   0xE838, nullptr, ui::word(ui::Word::FileExplorer)},
        {kSearch,     0xE721, nullptr, text_of(Text::SearchMode)},
        {kRun,        0xE756, nullptr, ui::word(ui::Word::Run)},
        {0},
        {kRestart,    0xE777, nullptr, ui::word(ui::Word::Restart)},
        {kShutDown,   0xE7E8, nullptr, ui::word(ui::Word::ShutDown), true},
        {kDesktop,    0xE7F4, nullptr, ui::word(ui::Word::ShowDesktop)},
    };
    switch (show_fluent_menu(std::move(items), at)) {
        case kApps: ui::open(L"control.exe", L"appwiz.cpl"); break;
        case kPower: ui::open(L"control.exe", L"powercfg.cpl"); break;
        case kSystem: ui::open(L"control.exe", L"sysdm.cpl"); break;
        case kDevMgmt: ui::open(L"control.exe", L"hdwwiz.cpl"); break;
        case kNet: ui::open(L"control.exe", L"ncpa.cpl"); break;
        case kDisk: ui::open(L"diskmgmt.msc"); break;
        case kPowerShell: ui::open(L"powershell.exe"); break;
        case kCmd: ui::open(L"cmd.exe"); break;
        case kTasks: ui::open(L"taskmgr.exe"); break;
        case kSettings: ui::open(L"control.exe"); break;
        case kExplorer: explorer(); break;
        case kSearch: start::toggle(); break;
        case kRun: ui::run_dialog(g_window); break;
        case kRestart: ui::end_session(true); break;
        case kShutDown: ui::end_session(false); break;
        case kDesktop: show_desktop(); break;
    }
}

static void status_menu(POINT at) {
    enum { kMixer = 1, kSound, kNetwork, kPower, kTaskbar };
    std::vector<MenuEntry> items = {
        {kMixer,   0xE9E9, nullptr, text_of(Text::VolumeMixer)},
        {kSound,   0xE767, nullptr, L"Sound settings"},
        {kNetwork, 0xE701, nullptr, L"Network settings"},
        {kPower,   0xE945, nullptr, L"Power Options"},
        {0},
        {kTaskbar, 0xE713, nullptr, text_of(Text::TaskbarSettings)},
    };
    switch (show_fluent_menu(std::move(items), at)) {
        case kMixer: status::open_mixer(); break;
        case kSound:
            if (status::has_android()) ui::to_android(L"settings", L"sound");
            else ui::open(L"control.exe", L"mmsys.cpl");
            break;
        case kNetwork:
            if (status::has_android()) ui::to_android(L"settings", L"internet");
            else ui::open(L"control.exe", L"ncpa.cpl");
            break;
        case kPower: ui::open(L"control.exe", L"powercfg.cpl"); break;
        case kTaskbar: show_settings(); break;
    }
}

static void clock_menu(POINT at) {
    enum { kDateTime = 1, kNotif, kTaskbar };
    std::vector<MenuEntry> items = {
        {kDateTime, 0xE787, nullptr, L"Adjust date and time"},
        {kNotif,    0xEA8F, nullptr, ui::word(ui::Word::Notifications)},
        {0},
        {kTaskbar,  0xE713, nullptr, text_of(Text::TaskbarSettings)},
    };
    switch (show_fluent_menu(std::move(items), at)) {
        case kDateTime: ui::open(L"control.exe", L"timedate.cpl"); break;
        case kNotif: tray::toggle_list(); break;
        case kTaskbar: show_settings(); break;
    }
}

struct Key { UINT modifiers, vk; };
static const Key kKeys[] = {
    {MOD_ALT, VK_TAB}, {MOD_ALT | MOD_SHIFT, VK_TAB}, {MOD_WIN, VK_TAB}, {MOD_WIN, 'E'}, {MOD_WIN, 'R'}, {MOD_WIN, 'D'},
    {MOD_WIN, 'M'}, {MOD_WIN, 'S'}, {MOD_WIN, 'N'}, {MOD_WIN, 'A'}, {MOD_WIN, 'X'},
    {MOD_WIN, VK_LEFT}, {MOD_WIN, VK_RIGHT}, {MOD_WIN, VK_UP}, {MOD_WIN, VK_DOWN}, {MOD_CONTROL | MOD_SHIFT, VK_ESCAPE},
    {MOD_WIN | MOD_CONTROL, 'D'}, {MOD_WIN | MOD_CONTROL, VK_LEFT}, {MOD_WIN | MOD_CONTROL, VK_RIGHT}, {MOD_WIN | MOD_CONTROL, VK_F4},
};

static void key(const Key &k) {
    if (k.modifiers == (MOD_WIN | MOD_CONTROL)) {
        switcher::hide();  // it shows the windows of the desktop that is left
        if (k.vk == 'D') switcher::add_desktop(true);
        else if (k.vk == VK_LEFT) switcher::switch_desktop(switcher::current_desktop() - 1);
        else if (k.vk == VK_RIGHT) switcher::switch_desktop(switcher::current_desktop() + 1);
        else if (k.vk == VK_F4) switcher::close_desktop(switcher::current_desktop());
        return;
    }
    if (k.vk == VK_TAB) return k.modifiers & MOD_WIN ? switcher::toggle() : switcher::step(k.modifiers & MOD_SHIFT);
    switch (k.vk) {
        case 'E': explorer(); break;
        case 'R': ui::run_dialog(g_window); break;
        case 'D':
        case 'M': show_desktop(); break;
        case 'S': start::toggle(); break;
        case 'N': tray::toggle_list(); break;
        case 'A': status::toggle(); break;
        case 'X': {
            const RECT sr = on_screen({Part::Start});
            start_menu({sr.left + px(12), sr.top});
            break;
        }
        case VK_ESCAPE: ui::open(L"taskmgr.exe"); break;
        default: snap(k.vk);
    }
}

static void click(Place p, POINT at) {
    hide_preview();
    bool dismiss_bar = false;
    switch (p.part) {
        case Part::Start: start::toggle(); break;
        case Part::Search: start::toggle(); break;
        case Part::Tasks: switcher::toggle(); break;
        case Part::App: {
            const BarLayout l = compute_layout();
            if (p.index < 0 || p.index >= static_cast<int>(l.slots.size())) break;
            const Slot &s = l.slots[p.index];
            if (s.windows.empty()) {
                if (s.pin_index >= 0 && s.pin_index < static_cast<int>(g_pinned.size()))
                    ui::open(g_pinned[s.pin_index].path.c_str());
            } else if (s.windows.size() == 1) {
                HWND rw = s.windows[0];
                if (rw == g_active && !IsIconic(rw)) {
                    ShowWindowAsync(rw, SW_MINIMIZE);
                    g_active = nullptr;
                } else {
                    bring(rw);
                }
            } else {
                auto it = std::find(s.windows.begin(), s.windows.end(), g_active);
                if (it != s.windows.end() && !IsIconic(*it)) {
                    size_t next = (static_cast<size_t>(it - s.windows.begin()) + 1) % s.windows.size();
                    bring(s.windows[next]);
                } else {
                    bring(s.windows[0]);
                }
            }
            dismiss_bar = true;
            break;
        }
        case Part::PageUp:
            if (g_app_page > 0) --g_app_page;
            break;
        case Part::PageDown: {
            const BarLayout l = compute_layout();
            if (g_app_page + 1 < l.page_count) ++g_app_page;
            break;
        }
        case Part::Desktop: show_desktop(); dismiss_bar = true; break;
        case Part::Status: status::toggle(); break;
        case Part::Lang: language_menu(at); break;
        case Part::Clock: tray::toggle_list(); break;
        case Part::Overflow: tray::toggle_overflow(); break;
        case Part::Tray: tray::mouse(p.index, WM_LBUTTONUP, at); break;
        default: break;
    }
    changed();
    if (dismiss_bar && g_auto_hide && g_auto_revealed && !any_popup_open()) hide_autohidden();
}

// ---- messages -----------------------------------------------------------------------------------

// SHAppBarMessage: where the taskbar is. Docking other bars is not possible.
static LRESULT app_bar(const COPYDATASTRUCT &data) {
    struct Request {
        DWORD size, window;
        UINT callback, edge;
        RECT rect;
        LONGLONG param;
        DWORD message, above_message;  // a 32-bit program leaves what it had in memory above each of the three
        DWORD shared, above_shared;
        DWORD process, above_process;
    };
    if (data.cbData < sizeof(Request)) return FALSE;
    const auto &q = *static_cast<const Request *>(data.lpData);
    if (q.message != ABM_GETTASKBARPOS || !q.shared) return FALSE;
    // shlwapi exports these two without names.
    using Lock = void *(WINAPI *)(HANDLE, DWORD);
    using Unlock = BOOL(WINAPI *)(void *);
    HMODULE m = GetModuleHandleW(L"shlwapi.dll");
    auto lock = m ? reinterpret_cast<Lock>(reinterpret_cast<void *>(GetProcAddress(m, MAKEINTRESOURCEA(8)))) : nullptr;
    auto unlock = m ? reinterpret_cast<Unlock>(reinterpret_cast<void *>(GetProcAddress(m, MAKEINTRESOURCEA(9)))) : nullptr;
    if (!lock || !unlock) return FALSE;
    auto *out = static_cast<Request *>(lock(reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(q.shared)), q.process));
    if (!out) return FALSE;
    GetWindowRect(g_window, &out->rect);
    out->edge = g_side == Side::Top ? ABE_TOP : g_side == Side::Left ? ABE_LEFT : g_side == Side::Right ? ABE_RIGHT : ABE_BOTTOM;
    unlock(out);
    return TRUE;
}

// With another scale everything in a popup has another size. The one in front closes, as when another window comes to the front.
static void close_popup() {
    HWND front = GetForegroundWindow();
    if (GetWindowThreadProcessId(front, nullptr) == GetCurrentThreadId()) SendMessageW(front, WM_ACTIVATE, WA_INACTIVE, 0);
    start::hide();  // while the desktop starts, it would come to the front again
    status::hide();
    switcher::hide();
    hide_preview();
    hide_settings();
    close_fluent_menu();
}

// The popups that are open go to their places on the screen as it is now. After place(): they go by the work area and the taskbar.
static void fit_popups() {
    GUITHREADINFO ours{sizeof ours};
    if (GetGUIThreadInfo(GetCurrentThreadId(), &ours) && ours.hwndMenuOwner) EndMenu();  // a menu of ours would stay where it is; EndMenu() ends anybody's
    close_fluent_menu();
    start::fit();
    switcher::fit();
    tray::fit();
    status::fit();
    hide_preview();
    draw_settings();
}

static LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_shell_hook && msg) {
        if (wp == HSHELL_TASKMAN) {
            start::toggle();
        } else if (wp == HSHELL_FLASH) {
            for (Button &b : g_buttons)
                if (b.window == reinterpret_cast<HWND>(lp) && b.window != g_active) b.alert = true;
        }
        refresh();
        changed();
        return 0;
    }
    if (msg == look_message()) {
        ui::load_theme();
        if (g_edge != static_cast<int>(wp)) {  // all programs hear of another work area
            g_edge = static_cast<int>(wp);
            place();
        }
        fit_popups();
        changed();
        return 0;
    }
    POINT p = Canvas::pointer(w, lp);
    switch (msg) {
        case kDrawBar:
            g_draw_queued = false;
            draw_bar();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            EndPaint(w, &ps);
            draw_bar();
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            if (wp == kPreviewHide) {
                KillTimer(w, kPreviewHide);
                if (!g_preview_over && preview_windows_of(g_hover).empty()) hide_preview();
                return 0;
            }
            if (wp == kAutoHide) {
                check_autohide();
                return 0;
            }
            if (wp == kEdgePoll) {
                poll_edge_swipe();
                return 0;
            }
            if (wp == kProgressAnim) {
                changed();
                return 0;
            }
            if (wp == kAutoSlide) {
                step_auto_slide();
                return 0;
            }
            {
                const bool news = tray::tidy();
                const bool status_changed = status::refresh();
                const bool now_mouse = status::mouse_mode();
                if (now_mouse != g_mouse_ui) {
                    g_mouse_ui = now_mouse;
                    place();
                    fit_popups();
                    changed();
                    tell_reach();
                } else if (status_changed || news) {
                    changed();
                }
            }
            {
                const wchar_t before[8] = {g_lang[0], g_lang[1], g_lang[2], g_lang[3], g_lang[4], g_lang[5], g_lang[6], g_lang[7]};
                read_language();
                if (lstrcmpW(before, g_lang)) changed();
            }
            look_again();
            if (POINT at; !g_peeked.empty() && GetCursorPos(&at) && WindowFromPoint(at) != w) end_peek();  // nobody told that the pointer has left
            tell_reach();
            tell_autohide();
            files::look_at_drives();
            return 0;
        case WM_DISPLAYCHANGE: {
            const int before = px(96);
            ui::refresh_dpi();
            if (px(96) != before) close_popup();
            hide_tip();
            hide_preview();
            g_clicked = true;
            g_clicked_at = GetMessagePos();  // the taskbar may come under the resting pointer
            place();
            fit_popups();
            changed();
            wallpaper::fit(lp);
            return 0;
        }
        case WM_SETTINGCHANGE:
            // Programs started from now on get the variables an installer has added.
            if (lp && !lstrcmpiW(reinterpret_cast<const wchar_t*>(lp), L"Environment")) {
                using Regenerate = BOOL(WINAPI*)(void**, BOOL);
                void* env = nullptr;
                if (auto f = reinterpret_cast<Regenerate>(GetProcAddress(GetModuleHandleW(L"shell32.dll"), "RegenerateUserEnvironment")))
                    f(&env, TRUE);
            }
            if (wp == SPI_SETDESKWALLPAPER) wallpaper::paint(), switcher::forget_wallpaper();
            return 0;
        case WM_HOTKEY:
            if (wp < ARRAYSIZE(kKeys)) key(kKeys[wp]);
            return 0;
        case WM_COPYDATA: {
            const auto &data = *reinterpret_cast<COPYDATASTRUCT *>(lp);
            if (data.dwData == kStartProgram && data.lpData) {  // from the list in Android; does not wait for it
                programs::Program chosen{};
                chosen.path.assign(static_cast<const wchar_t *>(data.lpData), data.cbData / sizeof(wchar_t));
                programs::start(chosen);
                return TRUE;
            }
            return data.dwData == 0 ? app_bar(data) : tray::message(data);
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN: {
            if (g_menu_open) {
                close_fluent_menu();
                if (msg != WM_RBUTTONDOWN) {
                    g_dismissed_popup = true;
                    return 0;
                }
            }
            if (g_settings_shown && msg == WM_LBUTTONDOWN) {
                hide_settings();
                g_dismissed_popup = true;
                return 0;
            }
            hide_tip();
            hide_preview();
            g_clicked = true;
            g_clicked_at = GetMessagePos();
            Place at = place_at(p);
            if (msg == WM_LBUTTONDOWN) {
                g_pressed = at;
                if (at.part == Part::App || at.part == Part::Tray) {
                    g_drag_place = at;
                    g_drag_origin = p;
                    g_dragging_bar = false;
                    g_drag_dirty_pins = false;
                } else {
                    g_drag_place = {};
                }
                changed();
            }
            if (msg == WM_RBUTTONDOWN) g_rdown = at;
            if (msg == WM_MBUTTONDOWN) g_mdown = at;
            p = Canvas::on_screen(w, p);
            if (at.part == Part::Tray && msg != WM_MBUTTONDOWN) tray::mouse(at.index, msg, p);
            return 0;
        }
        case WM_MBUTTONUP: {
            if (g_dismissed_popup) {
                g_dismissed_popup = false;
                return 0;
            }
            Place at = place_at(p);
            Place down = g_mdown;
            g_mdown = {};
            hide_tip();
            hide_preview();
            if (at.part == Part::App && down == at) middle_click_slot(at.index);
            return 0;
        }
        case WM_LBUTTONUP: {
            if (g_dismissed_popup) {
                g_dismissed_popup = false;
                g_pressed = {};
                return 0;
            }
            const bool was_drag = g_dragging_bar;
            const Place drag_p = g_drag_place;
            const bool dirty_pins = g_drag_dirty_pins;
            if (was_drag) ReleaseCapture();
            hide_bar_drag();
            g_drag_place = {};
            g_dragging_bar = false;
            g_drag_dirty_pins = false;
            g_pressed = {};
            if (was_drag) {
                if (drag_p.part == Part::App && dirty_pins) save_pins();
                if (drag_p.part == Part::Tray) {
                    const Place drop = place_at(p);
                    const POINT sp = Canvas::on_screen(w, p);
                    RECT ov{};
                    const bool over_ov = tray::overflow_shown() && GetWindowRect(tray::overflow_window(), &ov) && PtInRect(&ov, sp);
                    if (drop.part == Part::Overflow || over_ov) tray::set_on_bar(drag_p.index, false);
                }
                changed();
                return 0;
            }
            Place at = place_at(p);
            p = Canvas::on_screen(w, p);
            click(at, p);
            return 0;
        }
        case WM_RBUTTONUP: {
            Place at = place_at(p);
            Place down = g_rdown;
            g_rdown = {};
            end_peek();
            hide_preview();
            p = Canvas::on_screen(w, p);
            if (at.part == Part::Start) start_menu(p);
            else if (at.part == Part::Status) status_menu(p);
            else if (at.part == Part::Clock) clock_menu(p);
            else if (at.part == Part::Tray) tray::mouse(at.index, msg, p);
            else if (at.part == Part::App) {
                if (down == at) {
                    slot_menu(at.index, p);
                } else {
                    const BarLayout l = compute_layout();
                    if (at.index >= 0 && at.index < static_cast<int>(l.slots.size()) && !l.slots[at.index].windows.empty())
                        PostMessageW(l.slots[at.index].windows[0], 0x313 /*WM_POPUPSYSTEMMENU*/, 0, MAKELPARAM(p.x, p.y));
                }
            }
            else menu(p);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g_drag_place.part != Part::None && (wp & MK_LBUTTON)) {
                const int dist = std::max(std::abs(p.x - g_drag_origin.x), std::abs(p.y - g_drag_origin.y));
                if (!g_dragging_bar && dist > px(8)) {
                    g_dragging_bar = true;
                    SetCapture(w);
                    changed();
                }
                if (g_dragging_bar) {
                    Place tgt = place_at(p);
                    if (g_drag_place.part == Part::App && tgt.part == Part::App && tgt.index != g_drag_place.index) {
                        const BarLayout l = compute_layout();
                        if (g_drag_place.index >= 0 && g_drag_place.index < static_cast<int>(l.slots.size()) &&
                            tgt.index >= 0 && tgt.index < static_cast<int>(l.slots.size())) {
                            const Slot &src = l.slots[g_drag_place.index], &dst = l.slots[tgt.index];
                            if (src.pin_index >= 0 && dst.pin_index >= 0 && src.pin_index != dst.pin_index) {
                                PinnedApp item = std::move(g_pinned[src.pin_index]);
                                g_pinned.erase(g_pinned.begin() + src.pin_index);
                                g_pinned.insert(g_pinned.begin() + std::clamp<int>(dst.pin_index, 0, static_cast<int>(g_pinned.size())), std::move(item));
                                g_drag_dirty_pins = true;
                                g_drag_place.index = tgt.index;
                                changed();
                            } else if (src.pin_index < 0 && dst.pin_index < 0 && !src.windows.empty() && !dst.windows.empty()) {
                                auto si = std::find_if(g_buttons.begin(), g_buttons.end(), [&](const Button &b) { return b.window == src.windows[0]; });
                                auto di = std::find_if(g_buttons.begin(), g_buttons.end(), [&](const Button &b) { return b.window == dst.windows[0]; });
                                if (si != g_buttons.end() && di != g_buttons.end() && si != di) {
                                    const size_t sidx = static_cast<size_t>(si - g_buttons.begin());
                                    const size_t didx = static_cast<size_t>(di - g_buttons.begin());
                                    Button moved = std::move(g_buttons[sidx]);
                                    g_buttons.erase(g_buttons.begin() + static_cast<ptrdiff_t>(sidx));
                                    g_buttons.insert(g_buttons.begin() + static_cast<ptrdiff_t>(std::min(didx, g_buttons.size())), std::move(moved));
                                    g_drag_place.index = tgt.index;
                                    changed();
                                }
                            }
                        }
                    } else if (g_drag_place.part == Part::Tray && tgt.part == Part::Tray && tgt.index != g_drag_place.index) {
                        tray::move(g_drag_place.index, tgt.index);
                        g_drag_place.index = tgt.index;
                        changed();
                    }
                    draw_bar_drag(compute_layout(), Canvas::on_screen(w, p));
                    return 0;
                }
            }
            Place at = place_at(p);
            if (at.part == Part::Tray) {
                tray::mouse(at.index, msg, Canvas::on_screen(w, p));
            }
            if (!(at == g_hover)) {
                if (g_hover.part == Part::Desktop && at.part != Part::Desktop) end_peek();
                g_hover = at;
                if (GetMessagePos() != g_clicked_at) g_clicked = false;
                hide_tip();
                if (g_preview_shown) {
                    if (std::vector<HWND> targets = preview_windows_of(at); !targets.empty()) {
                        const RECT r = on_screen(at);
                        show_preview(targets, (r.left + r.right) / 2, (r.top + r.bottom) / 2);
                    } else if (!g_preview_over) {
                        SetTimer(w, kPreviewHide, 220, nullptr);
                    }
                }
                changed();
                TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | TME_HOVER, w, 400};
                TrackMouseEvent(&t);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            hide_bar_drag();
            g_drag_place = {};
            g_dragging_bar = false;
            g_drag_dirty_pins = false;
            g_pressed = {};
            changed();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT sp{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(w, &sp);
            if (Canvas::from_right && !is_vertical()) sp.x = bar().right - sp.x;
            const Place at = place_at(sp);
            if (at.part == Part::Status) {
                status::wheel(GET_WHEEL_DELTA_WPARAM(wp));
            } else {
                const BarLayout l = compute_layout();
                if (l.page_count > 1) {
                    const int next = std::clamp(g_app_page + (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? -1 : 1), 0, l.page_count - 1);
                    if (next != g_app_page) {
                        g_app_page = next;
                        changed();
                    }
                }
            }
            return 0;
        }
        case WM_MOUSEHOVER:
            if (g_hover.part == Part::Desktop) begin_peek();
            show_tip_here();
            return 0;
        case WM_MOUSELEAVE:
            end_peek();
            g_hover = {};
            g_pressed = {};
            if (GetMessagePos() != g_clicked_at) g_clicked = false;
            hide_tip();
            if (g_preview_shown && !g_preview_over) SetTimer(w, kPreviewHide, 220, nullptr);
            changed();
            return 0;
        case WM_CLOSE: return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

static DWORD WINAPI run(void *) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ui::init();
    Canvas::from_right = right_to_left();

    // Programs look for the taskbar by this class name.
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof cls;
    cls.style = CS_DBLCLKS;
    cls.lpfnWndProc = proc;
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.lpszClassName = L"Shell_TrayWnd";
    RegisterClassExW(&cls);
    read_align();
    read_language();
    g_window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 0,
                               0, 0, 0, nullptr, nullptr, cls.hInstance, nullptr);
    if (g_window) {
        // ITaskbarList3 sends progress messages (0x0440 SetProgressValue, 0x0441 SetProgressState) to TaskbandHWND.
        cls.lpfnWndProc = taskband_proc;
        cls.lpszClassName = L"MSTaskListWClass";
        RegisterClassExW(&cls);
        SetPropW(g_window, L"TaskbandHWND", CreateWindowExW(0, cls.lpszClassName, L"", WS_CHILD, 0, 0, 0, 0, g_window, nullptr, cls.hInstance, nullptr));
        g_tb_created = RegisterWindowMessageW(L"TaskbarButtonCreated");
        // The desktop asks on which screen the taskbar is. Without an answer Windows does not keep the places of the icons: they are lost with
        // Refresh, and go back when they are dragged.
        SetPropW(g_window, L"TaskbarMonitor", MonitorFromWindow(g_window, MONITOR_DEFAULTTOPRIMARY));
        g_tip = ui::popup(L"PntTip", DefWindowProcW, WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
        g_bar_drag = ui::popup(L"PntBarDrag", DefWindowProcW, WS_EX_NOACTIVATE | WS_EX_TRANSPARENT);
        g_preview = ui::popup(L"PntPreview", preview_proc, WS_EX_NOACTIVATE);
        g_settings = ui::popup(L"PntTaskbarSettings", settings_proc);
        g_menu = ui::popup(L"PntBarMenu", menu_proc);
        cls.lpfnWndProc = sensor_proc;
        cls.lpszClassName = L"PntEdgeSensor";
        RegisterClassExW(&cls);
        g_sensor = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED, cls.lpszClassName, L"",
                                   WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, cls.hInstance, nullptr);
        if (g_sensor) SetLayeredWindowAttributes(g_sensor, 0, 1, LWA_ALPHA);
        tray::init();
        status::init();
        g_mouse_ui = status::mouse_mode();
        place();
        draw_bar();
        switcher::init();
        start::init();
        g_shell_hook = RegisterWindowMessageW(L"SHELLHOOK");
        RegisterShellHookWindow(g_window);
        for (int i = 0; i < static_cast<int>(ARRAYSIZE(kKeys)); i++)
            RegisterHotKey(g_window, i, kKeys[i].modifiers | (kKeys[i].vk == VK_TAB ? 0 : MOD_NOREPEAT), kKeys[i].vk);
        SetTimer(g_window, kClock, 1000, nullptr);
        // Programs that run already put their icons here now.
        SendNotifyMessageW(HWND_BROADCAST, RegisterWindowMessageW(L"TaskbarCreated"), 0, 0);
        if (g_tb_created) SendNotifyMessageW(HWND_BROADCAST, g_tb_created, 0, 0);
    }
    SetEvent(g_ready);
    load_pins();  // reads their shortcuts and icons: the desktop does not wait for that
    changed();
    MSG msg;
    while (g_window && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

bool start() {
    g_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    if (!thread) return false;
    CloseHandle(thread);
    WaitForSingleObject(g_ready, INFINITE);
    return g_window != nullptr;
}

HWND window() { return g_window; }

void set_desktop(HWND desktop) { g_desktop = desktop; }
HWND desktop() { return g_desktop; }

}
