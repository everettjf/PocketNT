// The wallpaper: picture, solid color, or folder slideshow painted on the desktop window.
// The desktop icons live on a transparent layer in front of it.
#include "wallpaper.hpp"

#include "switcher.hpp"
#include "ui.hpp"

#include <objbase.h>
#include <shlwapi.h>
#include <wincodec.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>

namespace wallpaper {

template <typename T>
struct Ref {
    T *p = nullptr;
    ~Ref() {
        if (p) p->Release();
    }
    T *operator->() const { return p; }
    T **out() { return &p; }
};

static constexpr wchar_t kDesktopKey[] = L"Control Panel\\Desktop";
static constexpr wchar_t kColorsKey[] = L"Control Panel\\Colors";
static constexpr wchar_t kModeVal[] = L"BackgroundMode";
static constexpr wchar_t kSlideFolderVal[] = L"SlideshowFolder";
static constexpr wchar_t kSlideIntervalVal[] = L"SlideshowInterval";

static LPARAM g_size;  // screen size it was painted for
static std::vector<std::wstring> g_slides;
static std::wstring g_slides_dir;
static size_t g_slide_index = 0;
static ULONGLONG g_slide_at = 0;

static std::wstring default_wallpaper() {
    wchar_t dir[MAX_PATH] = L"";
    GetWindowsDirectoryW(dir, MAX_PATH);
    return std::wstring(dir) + L"\\Web\\Wallpaper\\Windows\\img0.jpg";
}

static std::wstring default_slideshow_folder() {
    wchar_t dir[MAX_PATH] = L"";
    GetWindowsDirectoryW(dir, MAX_PATH);
    return std::wstring(dir) + L"\\Web\\Wallpaper";
}

static bool is_image_file(const wchar_t *name) {
    const wchar_t *ext = PathFindExtensionW(name);
    if (!ext || !*ext) return false;
    return !lstrcmpiW(ext, L".jpg") || !lstrcmpiW(ext, L".jpeg") || !lstrcmpiW(ext, L".png") ||
           !lstrcmpiW(ext, L".bmp") || !lstrcmpiW(ext, L".gif") || !lstrcmpiW(ext, L".tif") ||
           !lstrcmpiW(ext, L".tiff");
}

static void collect_images(const std::wstring &dir, std::vector<std::wstring> &out, int depth = 0) {
    if (depth > 3 || out.size() >= 128) return;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        std::wstring full = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            collect_images(full, out, depth + 1);
        } else if (is_image_file(fd.cFileName)) {
            out.push_back(std::move(full));
            if (out.size() >= 128) break;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void ensure_slides() {
    const std::wstring dir = slideshow_folder();
    if (dir == g_slides_dir && !g_slides.empty()) return;
    g_slides_dir = dir;
    g_slides.clear();
    collect_images(dir, g_slides);
    std::sort(g_slides.begin(), g_slides.end());
    if (g_slide_index >= g_slides.size()) g_slide_index = 0;
}

Mode mode() {
    DWORD v = 0, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kModeVal, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS && v <= 2)
        return static_cast<Mode>(v);
    // Respect standard Windows solid-colour state when WallPaper is explicitly set to "".
    wchar_t path[MAX_PATH] = L"";
    DWORD bytes = sizeof path;
    if (RegGetValueW(HKEY_CURRENT_USER, kDesktopKey, L"WallPaper", RRF_RT_REG_SZ, nullptr, path, &bytes) == ERROR_SUCCESS && !path[0])
        return Mode::Solid;
    return Mode::Picture;
}

COLORREF solid_color() {
    wchar_t buf[64] = L"";
    DWORD bytes = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, kColorsKey, L"Background", RRF_RT_REG_SZ, nullptr, buf, &bytes) == ERROR_SUCCESS) {
        int r = 0, g = 0, b = 0;
        if (swscanf(buf, L"%d %d %d", &r, &g, &b) == 3)
            return RGB(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255));
    }
    return GetSysColor(COLOR_BACKGROUND);
}

std::wstring picture_path() {
    wchar_t path[MAX_PATH] = L"";
    DWORD bytes = sizeof path;
    if (RegGetValueW(HKEY_CURRENT_USER, kDesktopKey, L"WallPaper", RRF_RT_REG_SZ, nullptr, path, &bytes) == ERROR_SUCCESS && path[0])
        return path;
    return default_wallpaper();
}

std::wstring slideshow_folder() {
    wchar_t path[MAX_PATH] = L"";
    DWORD bytes = sizeof path;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kSlideFolderVal, RRF_RT_REG_SZ, nullptr, path, &bytes) == ERROR_SUCCESS && path[0])
        return path;
    return default_slideshow_folder();
}

int slideshow_minutes() {
    DWORD v = 5, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, ui::kKey, kSlideIntervalVal, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS && v >= 1 && v <= 1440)
        return static_cast<int>(v);
    return 5;
}

void set_picture(const wchar_t *path) {
    const DWORD m = static_cast<DWORD>(Mode::Picture);
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kModeVal, REG_DWORD, &m, sizeof m);
    std::wstring p = (path && *path) ? std::wstring(path) : picture_path();
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, p.data(), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    paint();
    switcher::forget_wallpaper();
}

void set_solid(COLORREF color) {
    const DWORD m = static_cast<DWORD>(Mode::Solid);
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kModeVal, REG_DWORD, &m, sizeof m);
    wchar_t rgb[32];
    wsprintfW(rgb, L"%d %d %d", GetRValue(color), GetGValue(color), GetBValue(color));
    RegSetKeyValueW(HKEY_CURRENT_USER, kColorsKey, L"Background", REG_SZ, rgb, static_cast<DWORD>((wcslen(rgb) + 1) * sizeof(wchar_t)));
    int elem = COLOR_BACKGROUND;
    SetSysColors(1, &elem, &color);
    wchar_t empty[2] = L"";
    RegSetKeyValueW(HKEY_CURRENT_USER, kDesktopKey, L"WallPaper", REG_SZ, empty, sizeof(wchar_t));
    paint();
    switcher::forget_wallpaper();
}

void set_slideshow(const wchar_t *folder, int minutes) {
    const DWORD m = static_cast<DWORD>(Mode::Slideshow);
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kModeVal, REG_DWORD, &m, sizeof m);
    if (folder && *folder) {
        RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kSlideFolderVal, REG_SZ, folder,
                        static_cast<DWORD>((wcslen(folder) + 1) * sizeof(wchar_t)));
        g_slides_dir.clear();
        g_slide_index = 0;
    }
    const DWORD mins = static_cast<DWORD>(std::clamp(minutes, 1, 1440));
    RegSetKeyValueW(HKEY_CURRENT_USER, ui::kKey, kSlideIntervalVal, REG_DWORD, &mins, sizeof mins);
    ensure_slides();
    g_slide_at = GetTickCount64();
    if (!g_slides.empty()) {
        std::wstring cur = g_slides[g_slide_index % g_slides.size()];
        RegSetKeyValueW(HKEY_CURRENT_USER, kDesktopKey, L"WallPaper", REG_SZ, cur.c_str(),
                        static_cast<DWORD>((cur.size() + 1) * sizeof(wchar_t)));
    }
    paint();
    switcher::forget_wallpaper();
}

void next_slide() {
    if (mode() != Mode::Slideshow) return;
    ensure_slides();
    if (g_slides.empty()) return;
    g_slide_index = (g_slide_index + 1) % g_slides.size();
    g_slide_at = GetTickCount64();
    const std::wstring &cur = g_slides[g_slide_index];
    RegSetKeyValueW(HKEY_CURRENT_USER, kDesktopKey, L"WallPaper", REG_SZ, cur.c_str(),
                    static_cast<DWORD>((cur.size() + 1) * sizeof(wchar_t)));
    paint();
    switcher::forget_wallpaper();
}

void tick() {
    if (mode() != Mode::Slideshow) return;
    const ULONGLONG now = GetTickCount64();
    if (!g_slide_at) {
        g_slide_at = now;
        return;
    }
    const ULONGLONG interval_ms = static_cast<ULONGLONG>(slideshow_minutes()) * 60000ULL;
    if (now - g_slide_at >= interval_ms) next_slide();
}

// Pixels of the file, cropped to the proportions of the screen; null if it is no picture.
static BYTE *load(const wchar_t *path, UINT width, UINT height) {
    Ref<IWICImagingFactory> wic;
    Ref<IWICBitmapDecoder> decoder;
    Ref<IWICBitmapFrameDecode> frame;
    Ref<IWICBitmapScaler> scaler;
    Ref<IWICBitmapClipper> clipper;
    Ref<IWICFormatConverter> converter;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
                                reinterpret_cast<void **>(wic.out()))))
        return nullptr;
    if (FAILED(wic->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.out())) ||
        FAILED(decoder->GetFrame(0, frame.out())))
        return nullptr;
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h) return nullptr;
    WICRect part = {0, 0, static_cast<INT>(w), static_cast<INT>(h)};
    if (static_cast<ULONGLONG>(w) * height > static_cast<ULONGLONG>(h) * width) {
        part.Width = static_cast<INT>(static_cast<ULONGLONG>(h) * width / height);
        part.X = (static_cast<INT>(w) - part.Width) / 2;
    } else {
        part.Height = static_cast<INT>(static_cast<ULONGLONG>(w) * height / width);
        part.Y = (static_cast<INT>(h) - part.Height) / 2;
    }
    if (part.Width < 1 || part.Height < 1) return nullptr;
    if (FAILED(wic->CreateBitmapClipper(clipper.out())) || FAILED(clipper->Initialize(frame.p, &part)) ||
        FAILED(wic->CreateBitmapScaler(scaler.out())) ||
        FAILED(scaler->Initialize(clipper.p, width, height, WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(converter.out())) ||
        FAILED(converter->Initialize(scaler.p, GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0,
                                     WICBitmapPaletteTypeCustom)))
        return nullptr;
    UINT bytes = width * height * 4;
    auto *pixels = static_cast<BYTE *>(HeapAlloc(GetProcessHeap(), 0, bytes));
    if (pixels && FAILED(converter->CopyPixels(nullptr, width * 4, bytes, pixels))) {
        HeapFree(GetProcessHeap(), 0, pixels);
        pixels = nullptr;
    }
    return pixels;
}

static bool active_picture(std::wstring &out) {
    const Mode m = mode();
    if (m == Mode::Solid) return false;
    if (m == Mode::Slideshow) {
        ensure_slides();
        if (!g_slides.empty()) {
            out = g_slides[g_slide_index % g_slides.size()];
            return true;
        }
    }
    out = picture_path();
    return !out.empty();
}

void paint() {
    const int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    g_size = MAKELPARAM(w, h);
    std::wstring path;
    BYTE *pixels = active_picture(path) ? load(path.c_str(), static_cast<UINT>(w), static_cast<UINT>(h)) : nullptr;
    HDC dc = GetDC(GetDesktopWindow());
    if (pixels) {
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        SetDIBitsToDevice(dc, 0, 0, static_cast<DWORD>(w), static_cast<DWORD>(h), 0, 0, 0, static_cast<UINT>(h), pixels, &bi,
                          DIB_RGB_COLORS);
        HeapFree(GetProcessHeap(), 0, pixels);
    } else {
        RECT all = {0, 0, w, h};
        HBRUSH br = CreateSolidBrush(solid_color());
        FillRect(dc, &all, br);
        DeleteObject(br);
    }
    ReleaseDC(GetDesktopWindow(), dc);
}

void fit(LPARAM size) {
    if (size != g_size) paint();
}

Canvas *thumbnail(int width, int height) {
    if (width <= 0 || height <= 0) return nullptr;
    auto *c = new Canvas(width, height);
    std::wstring path;
    BYTE *pixels = active_picture(path) ? load(path.c_str(), static_cast<UINT>(width), static_cast<UINT>(height)) : nullptr;
    if (pixels) {
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = width;
        bi.bmiHeader.biHeight = -height;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        SetDIBitsToDevice(c->dc, 0, 0, static_cast<DWORD>(width), static_cast<DWORD>(height), 0, 0, 0,
                          static_cast<UINT>(height), pixels, &bi, DIB_RGB_COLORS);
        HeapFree(GetProcessHeap(), 0, pixels);
    } else {
        c->fill({0, 0, width, height}, solid_color());
    }
    return c;
}

}  // namespace wallpaper
