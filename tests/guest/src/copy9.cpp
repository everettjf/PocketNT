// A picture that Direct3D 9 copies into the program's own memory is there when the call is back, also without a lock: WPF takes the first
// picture of a window with AllowsTransparency from there. Then the usual way, with a lock, and again without one.
#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <initializer_list>

#define CK(x) do { HRESULT hr = (x); if (FAILED(hr)) { printf("FAILED %s: %08lx\n", #x, hr); return 1; } } while (0)

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const UINT w = 720, h = 460;
    HWND window = CreateWindowA("STATIC", "copy9", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, nullptr, nullptr);
    IDirect3D9Ex* d3d;
    CK(Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d));
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE, pp.SwapEffect = D3DSWAPEFFECT_DISCARD, pp.hDeviceWindow = window, pp.BackBufferFormat = D3DFMT_UNKNOWN;
    IDirect3DDevice9Ex* d;
    CK(d3d->CreateDeviceEx(0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, nullptr, &d));
    IDirect3DSurface9 *target, *own, *usual;
    CK(d->CreateRenderTarget(w, h, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &target, nullptr));
    auto* bits = static_cast<DWORD*>(VirtualAlloc(nullptr, w * h * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    void* memory = bits;
    CK(d->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &own, &memory));
    CK(d->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &usual, nullptr));
    for (DWORD colour : {0xFF112233ul, 0x80445566ul}) {
        CK(d->ColorFill(target, nullptr, colour));
        CK(d->GetRenderTargetData(target, own));
        printf("in its own memory: %08lx %08lx\n", bits[0], bits[w * h - 1]);
    }
    for (DWORD colour : {0xFF778899ul, 0xFFAABBCCul}) {
        CK(d->ColorFill(target, nullptr, colour));
        CK(d->GetRenderTargetData(target, usual));
        D3DLOCKED_RECT r;
        CK(usual->LockRect(&r, nullptr, D3DLOCK_READONLY));
        printf("with a lock: %08lx\n", *static_cast<DWORD*>(r.pBits));
        CK(usual->UnlockRect());
    }
    CK(d->ColorFill(target, nullptr, 0xFFDDEEFF));
    CK(d->GetRenderTargetData(target, own));
    printf("in its own memory: %08lx %08lx\n", bits[0], bits[w * h - 1]);
}
