// The system device enumerator as a 32-bit program finds it: the video capture
// category lists the camera, and another category is answered by Windows' own
// devenum. With POCKETNT_CAMERA=test the camera is the test one.
#include <initguid.h>
#include <windows.h>
#include <dshow.h>
#include <stdio.h>

static int list(ICreateDevEnum *devices, REFCLSID category, const char *what, bool names) {
    IEnumMoniker *all = nullptr;
    HRESULT hr = devices->CreateClassEnumerator(category, &all, 0);
    int count = 0;
    if (all) {
        for (IMoniker *m = nullptr; all->Next(1, &m, nullptr) == S_OK; m->Release()) {
            ++count;
            if (names) {
                IPropertyBag *bag = nullptr;
                if (SUCCEEDED(m->BindToStorage(nullptr, nullptr, IID_PPV_ARGS(&bag)))) {
                    VARIANT v;
                    VariantInit(&v);
                    if (SUCCEEDED(bag->Read(L"FriendlyName", &v, nullptr))) printf("  %ls\n", v.bstrVal);
                    VariantClear(&v);
                    bag->Release();
                }
            }
        }
        all->Release();
    }
    if (names) printf("%s: %08lx, devices: %d\n", what, hr, count);
    else printf("%s answered: %d\n", what, hr == S_OK || hr == S_FALSE);
    return hr == S_OK || hr == S_FALSE;
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ICreateDevEnum *devices = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices));
    printf("system device enum: %08lx\n", hr);
    if (FAILED(hr)) return 1;
    int ok = list(devices, CLSID_VideoInputDeviceCategory, "video capture", true);
    ok = list(devices, CLSID_AudioInputDeviceCategory, "audio capture", false) && ok;
    devices->Release();
    CoUninitialize();
    return ok ? 0 : 1;
}
