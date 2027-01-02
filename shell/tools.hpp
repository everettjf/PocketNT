#pragma once
#include "ui.hpp"

// Floating taskbar tray tools: Emoji & more picker (Win+.) and Virtual Touchpad.
namespace tools {
void init();
void toggle_emoji();
void hide_emoji();
bool emoji_shown();
void toggle_touchpad();
void hide_touchpad();
bool touchpad_shown();
void fit();
}
