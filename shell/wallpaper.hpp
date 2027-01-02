#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>

#include <string>

#include "canvas.hpp"

namespace wallpaper {

enum class Mode { Picture = 0, Solid = 1, Slideshow = 2 };

Mode mode();
COLORREF solid_color();
std::wstring picture_path();
std::wstring slideshow_folder();
int slideshow_minutes();

void set_picture(const wchar_t *path);
void set_solid(COLORREF color);
void set_slideshow(const wchar_t *folder, int minutes);
void next_slide();
void tick();  // advances slideshow when interval elapses

void paint();  // reads the user's setting again; needs COM
void fit(LPARAM size);  // the same for a screen of another size, as WM_DISPLAYCHANGE tells it
Canvas *thumbnail(int width, int height);  // pure wallpaper picture or solid colour, without any open windows

}  // namespace wallpaper
