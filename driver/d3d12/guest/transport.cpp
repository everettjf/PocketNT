#include <windows.h>
#include "protocol.h"
#include "../../vulkan/protocol.hpp"

namespace {
#if defined(__x86_64__)
constexpr auto kDriver = L"pntvk64.dll";
#else
constexpr auto kDriver = L"pntvk.dll";
#endif
using Call = int (*)(uint32_t, const void*, uint32_t, void*, uint32_t*);
using Upload = void* (*)();
INIT_ONCE resolution = INIT_ONCE_STATIC_INIT;
Call call = nullptr;
Upload upload = nullptr;

BOOL CALLBACK resolve(PINIT_ONCE, PVOID, PVOID*) {
    HMODULE lib = LoadLibraryExW(kDriver, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (lib) {
        call = reinterpret_cast<Call>(GetProcAddress(lib, "pntDirect3D12Call"));
        upload = reinterpret_cast<Upload>(GetProcAddress(lib, "pntDirect3D12Upload"));
    }
    return TRUE;
}
}

extern "C" int pw12_transport(const void* input, uint32_t size, void* output, uint32_t* room) {
    static_assert(PW12_MAX_BYTES == pntvk::kDirect3D12Limit);
    InitOnceExecuteOnce(&resolution, resolve, nullptr, nullptr);
    return call && call(uint32_t(pntvk::Direct3D12Call::Command), input, size, output, room);
}

extern "C" void* pw12_upload_buffer() {
    static_assert(PW12_UPLOAD_BYTES == pntvk::kDirect3D12Upload);
    // The guest calls this with its transport lock already held.
    static void* mapping = nullptr;
    static bool attempted = false;
    if (!attempted) {
        attempted = true;
        if (upload) mapping = upload();
    }
    return mapping;
}
