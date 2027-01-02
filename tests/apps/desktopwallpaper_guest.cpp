// Full guest desktop smoke. Start the candidate pntshell normally in an
// isolated root, then run this client. It only queries the registered COM
// object; it never changes the wallpaper or prints the path or monitor ID.
#include <windows.h>
#include <shobjidl.h>
#include <cstdio>

int main() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    IDesktopWallpaper *wall = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_DesktopWallpaper, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&wall));
    if (FAILED(hr)) { std::printf("desktop wallpaper COM unavailable: %08lx\n", static_cast<unsigned long>(hr)); CoUninitialize(); return 1; }
    UINT count = 0;
    LPWSTR id = nullptr, on_display = nullptr, everywhere = nullptr;
    RECT rect{};
    DESKTOP_WALLPAPER_POSITION position{};
    bool ok = SUCCEEDED(wall->GetMonitorDevicePathCount(&count)) && count == 1 &&
              SUCCEEDED(wall->GetMonitorDevicePathAt(0, &id)) && id && *id &&
              SUCCEEDED(wall->GetMonitorRECT(id, &rect)) && !IsRectEmpty(&rect) &&
              SUCCEEDED(wall->GetWallpaper(id, &on_display)) && on_display &&
              SUCCEEDED(wall->GetWallpaper(nullptr, &everywhere)) && everywhere && !wcscmp(on_display, everywhere) &&
              SUCCEEDED(wall->GetPosition(&position)) && position == DWPOS_FILL &&
              wall->GetMonitorRECT(L"unknown fixture id", &rect) == E_INVALIDARG;
    CoTaskMemFree(everywhere);
    CoTaskMemFree(on_display);
    CoTaskMemFree(id);
    wall->Release();
    CoUninitialize();
    std::puts(ok ? "live desktop wallpaper COM: PASS" : "live desktop wallpaper COM: FAIL");
    return ok ? 0 : 1;
}
