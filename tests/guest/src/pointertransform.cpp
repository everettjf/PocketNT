// No real input has been received. An explicit posted pointer message does
// not give this process a kernel input transform. The native negative
// behavior is independent of display DPI or the foreground desktop.
#include <windows.h>
#include <cstdio>
#include <cstdint>

using Query = BOOL(WINAPI*)(UINT32, UINT32, INPUT_TRANSFORM*);
int main() {
    auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"GetPointerInputTransform"));
    if (!query) return 1;
    auto check = [&](UINT32 id, UINT32 count, bool buffer) {
        uint32_t words[32];
        for (auto& x : words) x=0xabadcafe;
        SetLastError(0x1abc);
        BOOL ok=query(id,count,buffer?reinterpret_cast<INPUT_TRANSFORM*>(words):nullptr);
        bool untouched=true;
        for (auto x:words) untouched=untouched && x==0xabadcafe;
        return !ok && GetLastError()==ERROR_INVALID_PARAMETER && untouched;
    };
    bool no_sample=check(1,1,true)&&check(0,1,true)&&check(0xffff,1,true);
    bool invalid=check(1,0,true)&&check(1,2,true)&&check(1,1,false);
    printf("no available pointer transform: %d\n",no_sample);
    printf("invalid history or output: %d\n",invalid);

    HWND w=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,40,40,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!w) return 2;
    MSG msg{};
    // This is a negative control, never accepted as a real input frame.
    BOOL posted=PostMessageW(w,WM_POINTERDOWN,1,0);
    bool popped=!posted || PeekMessageW(&msg,w,WM_POINTERDOWN,WM_POINTERDOWN,PM_REMOVE);
    bool not_real=popped && check(1,1,true);
    printf("posted message is not an input frame: %d\n",not_real);
    DestroyWindow(w);
    return no_sample&&invalid&&not_real?0:3;
}
