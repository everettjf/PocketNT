// A clip on the parent visual must also clip its child's WARP surface, including after the radius changes.
#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <cstdio>

#define TRY(x) do { HRESULT h_ = (x); if (FAILED(h_)) { std::printf("%s: %08lx\n", #x, h_); return 2; } } while (0)

static HRESULT radius(IDCompositionRectangleClip* c, float value) {
    HRESULT hr = c->SetTopLeftRadiusX(value);
    if (SUCCEEDED(hr)) hr = c->SetTopLeftRadiusY(value);
    if (SUCCEEDED(hr)) hr = c->SetTopRightRadiusX(value);
    if (SUCCEEDED(hr)) hr = c->SetTopRightRadiusY(value);
    if (SUCCEEDED(hr)) hr = c->SetBottomLeftRadiusX(value);
    if (SUCCEEDED(hr)) hr = c->SetBottomLeftRadiusY(value);
    if (SUCCEEDED(hr)) hr = c->SetBottomRightRadiusX(value);
    if (SUCCEEDED(hr)) hr = c->SetBottomRightRadiusY(value);
    return hr;
}

static bool pixels(HWND w, bool rounded) {
    for (int i = 0; i < 20; ++i) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(10);
    }
    POINT o{};
    ClientToScreen(w, &o);
    HDC dc = GetDC(nullptr);
    auto at = [&](int x, int y) { return GetPixel(dc, o.x + x, o.y + y); };
    const COLORREF back = RGB(0, 0, 255), fill = RGB(0, 255, 0);
    const COLORREF corner = rounded ? back : fill;
    bool ok = at(4, 4) == back && at(11, 11) == corner && at(88, 11) == corner &&
              at(11, 88) == corner && at(88, 88) == corner && at(12, 50) == fill && at(50, 50) == fill;
    ReleaseDC(nullptr, dc);
    return ok;
}

int main() {
    SetProcessDPIAware();
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"RoundedVisualProbe";
    wc.hbrBackground = CreateSolidBrush(RGB(0, 0, 255));
    if (!RegisterClassW(&wc)) return 2;
    HWND w = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"",
                             WS_POPUP | WS_VISIBLE, 40, 40, 104, 104, nullptr, nullptr, wc.hInstance, nullptr);
    if (!w) return 2;
    RedrawWindow(w, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);

    ID3D11Device* dev; ID3D11DeviceContext* ctx; IDXGIDevice* dxgi;
    IDCompositionDevice* comp; IDCompositionTarget* target;
    IDCompositionVisual *root, *child; IDCompositionSurface* surface; IDCompositionRectangleClip* clip;
    TRY(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                           nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx));
    TRY(dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi)));
    TRY(DCompositionCreateDevice(dxgi, __uuidof(IDCompositionDevice), reinterpret_cast<void**>(&comp)));
    TRY(comp->CreateTargetForHwnd(w, TRUE, &target)); TRY(comp->CreateVisual(&root)); TRY(comp->CreateVisual(&child));
    TRY(comp->CreateSurface(100, 100, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &surface));
    ID3D11Texture2D* texture; ID3D11RenderTargetView* view; POINT offset;
    TRY(surface->BeginDraw(nullptr, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&texture), &offset));
    TRY(dev->CreateRenderTargetView(texture, nullptr, &view));
    const float green[4] = {0, 1, 0, 1};
    ctx->ClearRenderTargetView(view, green); TRY(surface->EndDraw()); view->Release(); texture->Release();

    TRY(comp->CreateRectangleClip(&clip)); TRY(clip->SetLeft(10.f)); TRY(clip->SetTop(10.f));
    TRY(clip->SetRight(90.f)); TRY(clip->SetBottom(90.f));
    TRY(child->SetContent(surface)); TRY(root->AddVisual(child, FALSE, nullptr)); TRY(root->SetClip(clip)); TRY(target->SetRoot(root));

    bool passed = true;
    for (int stage = 0; stage < 3; ++stage) {
        bool rounded = stage == 1;
        TRY(radius(clip, rounded ? 28.f : 0.f)); TRY(comp->Commit()); TRY(comp->WaitForCommitCompletion());
        bool ok = pixels(w, rounded); passed &= ok;
        std::printf("%s: %s\n", stage == 0 ? "square" : rounded ? "rounded" : "square again", ok ? "PASS" : "FAIL");
    }
    target->Release(); root->Release(); child->Release(); clip->Release(); surface->Release();
    comp->Release(); dxgi->Release(); ctx->Release(); dev->Release(); DestroyWindow(w); DeleteObject(wc.hbrBackground);
    return passed ? 0 : 1;
}