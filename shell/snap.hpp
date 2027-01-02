#pragma once
#include "ui.hpp"

// Windows 11 top-edge Snap Layouts bar when dragging a window to the top of the screen.
namespace snap {

void init();
void fit();
bool enabled();
void set_enabled(bool on);
bool shown();
void hide();

}  // namespace snap
