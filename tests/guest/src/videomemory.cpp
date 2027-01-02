// IDXGIAdapter3::SetVideoMemoryReservation, which Unreal Engine calls with Direct3D 12.
#include <windows.h>
#include <dxgi1_4.h>
#include <cstdio>
#include <initializer_list>

int main() {
    IDXGIFactory1* f = nullptr;
    IDXGIAdapter1* a = nullptr;
    IDXGIAdapter3* a3 = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f))) || FAILED(f->EnumAdapters1(0, &a)) ||
        FAILED(a->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&a3))))
        return std::printf("no adapter\n"), 1;
    DXGI_QUERY_VIDEO_MEMORY_INFO i{};
    for (UINT64 mb : {64, 0}) {
        HRESULT r = a3->SetVideoMemoryReservation(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, mb << 20);
        a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &i);
        std::printf("reserve %llu MB: %08lx, has %llu MB\n", static_cast<unsigned long long>(mb), static_cast<unsigned long>(r), static_cast<unsigned long long>(i.CurrentReservation >> 20));
    }
}
