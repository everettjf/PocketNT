// Each window of Windows in one of the computer's own (linux/desktop, --windows). Windows has its screen as always, which nobody sees,
// and each window its place on it. The display shows what is in a window and nothing else of the screen, and decides itself where its own
// window is and what is above it, so neither side has to follow the other there.
//
// On the desktop's connection the display says first:
//   A on
// and is then told of each window that is to be seen, new or changed:
//   W <hwnd> <owner> <x> <y> <width> <height> <flags><TAB>title
//       flags: 1 a menu, a tip and the like, 2 it can be sized, 4 minimized, 8 maximized, 16 full screen, 32 a tip, which takes no mouse
//   V <hwnd>                       it is gone
//   U <count>                      so many icons programs have in the tray, without the shell's own: they run on without a window
//   G <hwnd> <HT*>                 the user has begun to pull at it: 2 to move it, 10 to 17 at an edge
// It says:
//   A focus <hwnd>  |  A blur      which of them has the keyboard; the computer has it
//   A size <hwnd> <width> <height>,  A move <hwnd> <x> <y>,  A max <hwnd> <0|1>
//   A mouse <hwnd> <x> <y> <buttons> [<dx> <dy>]      from the window's corner
// For the picture of each it connects once more, and says there
//   A show <hwnd>
// f, d, g and o are as for the desktop (host.cpp). The picture has alpha, and its colours are multiplied by that.
//
// The idea, and how menus and the ends of a window are handed to the computer, come from the port of PocketNT to Wayland by andyching168.
#include "../boot.hpp"
#include "../nls.hpp"
#include "draw.hpp"
#include "window.hpp"

namespace pn::win32k {

namespace {

bool named(Window* w, const char16_t* name) { return w->cls && str(w->cls->name) == name; }

// The desktop, the taskbar, Start and what else is PocketNT's own there.
bool of_desktop(Window* w) {
    return !w->cls || named(w, u"Progman") || named(w, u"WorkerW") || named(w, u"Shell_TrayWnd") || str(w->cls->name).starts_with(u"Pnt");
}

bool is_menu(Window* w) { return named(w, u"#32768"); }

bool seen(Window* w) {
    if (!w->visible() || w->destroying || w->dead || !w->top_level() || of_desktop(w) || (w->server_proc && !is_menu(w))) return false;
    if (w->layered && !(w->layered & 8)) return false;           // not told how to look yet
    if ((w->exstyle() & 0x80020) == 0x80020) return false;       // shadows that programs draw around themselves: the mouse goes through
    if (w->style() & WS_MINIMIZE) return true;
    const Rect& r = w->rect();
    return w->surf && r.width() > 1 && r.height() > 1 && r.right > -10000 && r.bottom > -10000;  // some hide there
}

// One with a place of its own among the computer's windows. The others are shown with such a one.
bool stands_alone(Window* w) {
    if (is_menu(w)) return false;
    if (main_window(w)) return true;
    if ((w->style() & WS_CAPTION) == WS_CAPTION || (w->style() & WS_THICKFRAME)) return !(w->exstyle() & 0x08000000 /*WS_EX_NOACTIVATE*/);
    return false;
}

Window* host_of(Window* w) {
    Window* o = w->owner() ? w->owner()->top() : nullptr;
    for (int guard = 0; o && guard < 64; ++guard) {
        if (seen(o) && stands_alone(o)) return o;
        o = o->owner() ? o->owner()->top() : nullptr;
    }
    return nullptr;
}

// What a menu or a tip without an owner is shown with: the window in front, if it is of the same program, or another one of that.
Window* host_by_program(Window* w) {
    const Queue* q = find_queue(foreground_thread());
    if (Window* a = q ? window(q->active) : nullptr; a && a != w && (a->pid == w->pid || w->server_proc)) {
        if (seen(a) && stands_alone(a)) return a;
        if (Window* o = host_of(a)) return o;
    }
    for (Window* k = desktop()->first_child(); k; k = k->next())
        if (k != w && (k->tid == w->tid || k->pid == w->pid) && seen(k) && stands_alone(k) && !(k->style() & WS_MINIMIZE)) return k;
    return nullptr;
}

}  // namespace

std::string apart_line(Window* w) {
    if (!seen(w)) return {};
    const bool alone = stands_alone(w);
    Window* host = host_of(w);
    if (!host && !alone) host = host_by_program(w);
    const u32 s = w->style();
    u32 flags = (!alone && host ? 1 : 0) | (s & WS_THICKFRAME ? 2 : 0) | (s & WS_MINIMIZE ? 4 : 0) | (s & WS_MAXIMIZE ? 8 : 0);
    if (alone && !(s & (WS_MINIMIZE | WS_MAXIMIZE)) && fills_screen(w)) flags |= 16;
    if (named(w, u"tooltips_class32")) flags |= 32;
    const Rect r = apart_rect(w);
    std::u16string title = w->title();
    for (char16_t& ch : title)
        if (ch < 0x20) ch = u' ';
    std::string line = "W " + std::to_string(w->hwnd) + " " + std::to_string(host ? host->hwnd : 0);
    for (i32 v : {r.left, r.top, r.width(), r.height(), static_cast<i32>(flags)}) line += " " + std::to_string(v);
    return line + "\t" + cp_from_utf16(65001, title);
}

i32 apart_icons() {
    u32 shell = 0;
    for (Window* k = desktop()->first_child(); k && !shell; k = k->next())
        if (named(k, u"Shell_TrayWnd")) shell = k->pid;
    const Display& d = display();
    i32 n = 0;
    for (u32 i = 0; i < d.tray_count; ++i)
        if (const Window* w = window(d.tray[i].hwnd); w && w->pid != shell && !d.tray[i].hidden) ++n;
    return n;
}

bool apart_command(const std::string& line, std::string& input) {
    static u32 held;  // the mouse's buttons
    const char* l = line.c_str();
    unsigned long long hwnd = 0;
    int a = 0, b = 0, dx = 0, dy = 0;
    unsigned buttons = 0;
    if (const int n = std::sscanf(l, "A mouse %llu %d %d %u %d %d", &hwnd, &a, &b, &buttons, &dx, &dy); n >= 4) {
        Window* w = window(hwnd);
        if (!w) return false;
        // While a button is down the computer tells of the window where it was pressed, also over a menu that has opened since.
        display().pointed = held ? 0 : hwnd;
        held = buttons;
        const Rect r = apart_rect(w);
        input = "m " + std::to_string(r.left + a) + " " + std::to_string(r.top + b) + " " + std::to_string(buttons);
        if (n == 6) input += " " + std::to_string(dx) + " " + std::to_string(dy);
        return true;
    }
    if (line == "A blur") {
        Queue* q = find_queue(foreground_thread());
        if (!q) return true;
        if (Window* m = window(q->menu_owner)) post_message(m, 0x1F /*WM_CANCELMODE*/, 0, 0);
        // As when the user goes to another program. Here that is the desktop.
        for (Window* k = desktop()->first_child(); k; k = k->next())
            if (named(k, u"Progman") && k->visible()) return activate(nullptr, k), true;
        return true;
    }
    if (std::sscanf(l, "A %*s %llu %d %d", &hwnd, &a, &b) < 1) return false;
    Window* w = window(hwnd);
    if (!w) return false;
    const u32 s = w->style();
    const auto command = [&](u64 what) { post_message(w, 0x112 /*WM_SYSCOMMAND*/, what, 0); };
    if (line.starts_with("A focus ")) {
        const Queue* q = find_queue(foreground_thread());
        if (s & WS_MINIMIZE) command(0xF120 /*SC_RESTORE*/);
        else if (!(s & WS_DISABLED) && !(q && q->active == hwnd)) activate(nullptr, w);
    } else if (line.starts_with("A max ")) {
        if (!(s & WS_MINIMIZE) && ((s & WS_MAXIMIZE) != 0) != (a != 0)) command(a ? 0xF030 /*SC_MAXIMIZE*/ : 0xF120 /*SC_RESTORE*/);
    } else if (line.starts_with("A size ")) {
        if (a < 1 || b < 1 || (s & WS_MINIMIZE) || !(s & (WS_THICKFRAME | WS_MAXIMIZE))) return false;
        const Rect is = apart_rect(w), r = w->rect();
        place_later(w, Rect{r.left, r.top, r.right + a - is.width(), r.bottom + b - is.height()}, 0x14 /*SWP_NOZORDER, SWP_NOACTIVATE*/);
    } else if (line.starts_with("A move ")) {
        if (s & WS_MINIMIZE) return false;
        const Rect is = apart_rect(w);
        place_later(w, offset(w->rect(), a - is.left, b - is.top), 0x15 /*and SWP_NOSIZE*/);
    } else return false;
    return true;
}

}  // namespace pn::win32k
