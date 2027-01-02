#pragma once
#include "ui.hpp"

#include <string>

namespace taskbar {
bool start();       // makes the taskbar on its own thread; true once its window exists
HWND window();
void set_desktop(HWND desktop);
HWND desktop();     // null until shell32 has made it
void set_edge(int edge);  // what to leave free at both sides, before start()
UINT look_message();      // to its window later on; wParam: as many pixels. The theme may be another one too
constexpr ULONG_PTR kStartProgram = 0x504E5453;  // to its window as WM_COPYDATA: the path of a program from the list

// For the shell's other windows, on the same thread.
enum class Side { Bottom = 0, Top = 1, Left = 2, Right = 3 };
Side side();              // which screen edge the taskbar is docked to
bool auto_hide();         // whether the taskbar hides automatically
void open_settings();     // opens the Taskbar settings panel
void reveal();            // reveals an auto-hidden taskbar temporarily
bool on_taskbar(HWND w);  // whether it has a button
HICON icon_of(HWND w);
void bring(HWND w);       // to the front, from the taskbar too
bool in_the_middle();     // where the icons are
bool start_on_bar();      // the Start menu rests on the taskbar instead of px(12) above it
void changed();           // draws it again
int arrow();              // the middle of the arrow for hidden icons, from the side that the taskbar begins at
void refresh_now();       // refreshes window list and redraws immediately
RECT tray_rect(int i);    // where an icon of the notification area is, on the screen; the arrow, for one behind it
void show_tip(const wchar_t *text, int middle, int bottom);
void hide_tip();
bool is_pinned(const std::wstring &path, const std::wstring &target = L"");
void toggle_pin(const std::wstring &path, const std::wstring &name = L"", const std::wstring &target = L"");
}
