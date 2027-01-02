// The PocketNT desktop paints a single monitor, with one static, fill-cropped
// image (or a solid color). Expose exactly that state to COM clients.
#include "wallpaper.hpp"
#include <shobjidl.h>
#include <shlwapi.h>

namespace wallpaper {
namespace {

bool monitor(DISPLAY_DEVICEW &d, RECT *rect = nullptr) {
    const auto primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW m{};
    m.cbSize = sizeof m;
    if (!primary || !GetMonitorInfoW(primary, &m) ||
        !EnumDisplayDevicesW(m.szDevice, 0, &d, EDD_GET_DEVICE_INTERFACE_NAME) || !d.DeviceID[0]) return false;
    if (rect) *rect = m.rcMonitor;
    return true;
}

struct Desktop final : IDesktopWallpaper {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDesktopWallpaper) return E_NOINTERFACE;
        *out = static_cast<IDesktopWallpaper *>(this);
        AddRef();
        return S_OK;
    }
    // The single STA shell owns these objects for the whole desktop session.
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetWallpaper(LPCWSTR id, LPWSTR *out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) {
            DISPLAY_DEVICEW d{sizeof d};
            if (!monitor(d) || lstrcmpiW(id, d.DeviceID)) return E_INVALIDARG;
        }
        return SHStrDupW(painted_path(), out);
    }
    HRESULT STDMETHODCALLTYPE GetMonitorDevicePathAt(UINT index, LPWSTR *out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        DISPLAY_DEVICEW d{sizeof d};
        if (index || !monitor(d)) return E_INVALIDARG;
        return SHStrDupW(d.DeviceID, out);
    }
    HRESULT STDMETHODCALLTYPE GetMonitorDevicePathCount(UINT *out) override {
        if (!out) return E_POINTER;
        DISPLAY_DEVICEW d{sizeof d};
        *out = monitor(d) ? 1 : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMonitorRECT(LPCWSTR id, RECT *out) override {
        if (!out) return E_POINTER;
        *out = {};
        DISPLAY_DEVICEW d{sizeof d};
        RECT rect{};
        if (!id || !monitor(d, &rect) || lstrcmpiW(id, d.DeviceID)) return E_INVALIDARG;
        *out = rect;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBackgroundColor(COLORREF *out) override {
        if (!out) return E_POINTER;
        *out = GetSysColor(COLOR_BACKGROUND);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPosition(DESKTOP_WALLPAPER_POSITION *out) override {
        if (!out) return E_POINTER;
        *out = DWPOS_FILL;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStatus(DESKTOP_SLIDESHOW_STATE *out) override {
        if (!out) return E_POINTER;
        *out = static_cast<DESKTOP_SLIDESHOW_STATE>(0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetWallpaper(LPCWSTR, LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(COLORREF) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPosition(DESKTOP_WALLPAPER_POSITION) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetSlideshow(IShellItemArray *) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSlideshow(IShellItemArray **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetSlideshowOptions(DESKTOP_SLIDESHOW_OPTIONS, UINT) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetSlideshowOptions(DESKTOP_SLIDESHOW_OPTIONS *options, UINT *interval) override {
        if (!options || !interval) return E_POINTER;
        *options = static_cast<DESKTOP_SLIDESHOW_OPTIONS>(0);
        *interval = 0;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE AdvanceSlideshow(LPCWSTR, DESKTOP_SLIDESHOW_DIRECTION) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Enable(BOOL) override { return E_NOTIMPL; }
};

struct Factory final : IClassFactory {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IClassFactory) return E_NOINTERFACE;
        *out = static_cast<IClassFactory *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown *outer, REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        static Desktop desktop;
        return outer ? CLASS_E_NOAGGREGATION : desktop.QueryInterface(iid, out);
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }
};
} // namespace

DWORD register_desktop() {
    static Factory factory;
    DWORD cookie = 0;
    return SUCCEEDED(CoRegisterClassObject(CLSID_DesktopWallpaper, &factory, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &cookie)) ? cookie : 0;
}
} // namespace wallpaper
