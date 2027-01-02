#pragma once
#include "ui.hpp"

// Dedicated Windows 11-style Search flyout (separate from Start menu).
namespace search {
void init();
void open(const wchar_t *initial = nullptr);
void toggle();
void hide();
void fit();
bool shown();
}
