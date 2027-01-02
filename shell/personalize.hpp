#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>

namespace personalize {

void init();
void show();
void hide();
bool shown();
void fit();

}  // namespace personalize
