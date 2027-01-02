// Has the compositor of Wayland move or size a window, as if the user had pulled at a title bar of its own. SDL has that only for places
// that it knows of before the button goes down; here Windows says it after.
#pragma once
#include <SDL3/SDL.h>

namespace pull {

void start();  // once there is a display; does nothing without Wayland
bool begin(SDL_Window* window, int hit);  // HTCAPTION 2, HTLEFT 10 ... HTBOTTOMRIGHT 17; false: it is not Wayland's

}  // namespace pull
