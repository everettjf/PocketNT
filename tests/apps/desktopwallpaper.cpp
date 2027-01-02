// Host regression: build for Windows and run without starting the real shell.
// zig c++ -std=c++20 tests/apps/desktopwallpaper.cpp -luser32 -lole32 -lshlwapi -luuid -o desktopwallpaper.exe
// No real wallpaper is read, set, or registered by this test.
#include "../../shell/desktop_wallpaper.cpp"
#include <cstdio>
#include <cwchar>

namespace wallpaper {
static const wchar_t *picture = L"fixture.jpg";
const wchar_t *painted_path() { return picture; }
}

int main() {
    int passed = 0, failed = 0;
    auto check = [&](bool ok, const char *what) {
        if (ok) ++passed;
        else { ++failed; std::printf("FAIL: %s\n", what); }
    };
    wallpaper::Factory factory;
    IDesktopWallpaper *wall = nullptr;
    check(factory.CreateInstance(nullptr, IID_IDesktopWallpaper, reinterpret_cast<void **>(&wall)) == S_OK && wall, "activation");
    if (!wall) return 1;
    IUnknown *unsupported = nullptr;
    check(wall->QueryInterface(IID_IClassFactory, reinterpret_cast<void **>(&unsupported)) == E_NOINTERFACE && !unsupported, "wrong interface");
    check(factory.CreateInstance(wall, IID_IUnknown, reinterpret_cast<void **>(&unsupported)) == CLASS_E_NOAGGREGATION && !unsupported, "aggregation rejected");
    LPWSTR path = nullptr;
    check(wall->GetWallpaper(nullptr, &path) == S_OK && path && !wcscmp(path, L"fixture.jpg"), "painted picture");
    CoTaskMemFree(path);
    wallpaper::picture = L"";
    path = nullptr;
    check(wall->GetWallpaper(nullptr, &path) == S_OK && path && !*path, "solid color has no picture");
    CoTaskMemFree(path);
    check(wall->GetWallpaper(nullptr, nullptr) == E_POINTER, "missing out pointer");
    UINT count = 2;
    check(wall->GetMonitorDevicePathCount(&count) == S_OK && count <= 1, "primary display count");
    LPWSTR id = nullptr;
    check(wall->GetMonitorDevicePathAt(count, &id) == E_INVALIDARG && !id, "out of range");
    RECT r{};
    if (count) {
        check(wall->GetMonitorDevicePathAt(0, &id) == S_OK && id && *id, "monitor identity");
        check(wall->GetMonitorRECT(id, &r) == S_OK && r.right > r.left && r.bottom > r.top, "monitor bounds");
        CoTaskMemFree(id);
    }
    check(wall->GetMonitorRECT(L"does-not-exist", &r) == E_INVALIDARG && IsRectEmpty(&r), "unknown monitor");
    check(wall->GetMonitorRECT(nullptr, nullptr) == E_POINTER, "missing bounds");
    COLORREF color = CLR_INVALID;
    check(wall->GetBackgroundColor(&color) == S_OK && color == GetSysColor(COLOR_BACKGROUND), "background color");
    DESKTOP_WALLPAPER_POSITION position = DWPOS_TILE;
    check(wall->GetPosition(&position) == S_OK && position == DWPOS_FILL, "shell fill mode");
    check(wall->SetWallpaper(nullptr, L"unused") == E_NOTIMPL && wall->SetPosition(DWPOS_TILE) == E_NOTIMPL, "no false write success");
    wall->Release();
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
