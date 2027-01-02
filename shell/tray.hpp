#pragma once
#include "ui.hpp"

// The notification area: the icons programs put next to the clock, and what they have to say.
namespace tray {
void init();                                 // on the taskbar's thread
LRESULT message(const COPYDATASTRUCT &data);  // what shell32 sends for a program
bool tidy();                                  // forgets the icons of windows that are gone; true if any was

int count();
int on_bar();  // how many of them, the first ones, are next to the clock; the others are behind an arrow
HICON icon(int i);
const wchar_t *tip(int i);
void mouse(int i, UINT msg, POINT at);  // passes a click on
void move(int from, int to);            // drag-and-drop reorder among visible tray icons
void set_on_bar(int index, bool show_on_bar);  // drag between taskbar and overflow popup
HWND overflow_window();
bool overflow_shown();
bool list_shown();
void toggle_overflow();  // the icons behind the arrow, above it
int unread();
void toggle_list();  // the notifications there were
void fit();          // all of these to the screen and the colours as they are now
}
