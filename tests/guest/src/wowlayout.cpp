// Where a program can reserve memory, including the default linker base of old DLLs.
#include <windows.h>
#include <cstdio>

static constexpr SIZE_T kPage = 0x1000, kGranularity = 0x10000;

static bool rejected(void* at, SIZE_T size) {
    void* p = VirtualAlloc(at, size, MEM_RESERVE, PAGE_NOACCESS);
    if (p) VirtualFree(p, 0, MEM_RELEASE);
    return !p;
}

static bool address_limits(const SYSTEM_INFO& system) {
    if (system.dwPageSize != kPage || system.dwAllocationGranularity != kGranularity ||
        reinterpret_cast<ULONG_PTR>(system.lpMinimumApplicationAddress) != kGranularity) return false;
#if defined(__i386__)
    // WOW64 keeps the last 64 KB out of reach in both the 2 GB and the 4 GB layout.
    const auto* image = reinterpret_cast<const BYTE*>(GetModuleHandleW(nullptr));
    if (!image) return false;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + dos->e_lfanew);
    const bool large = (nt->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
    const ULONG_PTR end = large ? 0xffff0000u : 0x7fff0000u;
    if (reinterpret_cast<ULONG_PTR>(system.lpMaximumApplicationAddress) != end - 1 ||
        !rejected(reinterpret_cast<void*>(end), kPage)) return false;
    if (!large && !rejected(reinterpret_cast<void*>(0x80000000u), kPage)) return false;
#endif
    return rejected(reinterpret_cast<void*>(kGranularity - kPage), kPage);
}

// Equally sized requests must descend even when DLLs leave gaps between them.
static bool top_down(const SYSTEM_INFO& system) {
    void* first = VirtualAlloc(nullptr, kGranularity, MEM_RESERVE | MEM_TOP_DOWN, PAGE_NOACCESS);
    void* second = VirtualAlloc(nullptr, kGranularity, MEM_RESERVE | MEM_TOP_DOWN, PAGE_NOACCESS);
    const ULONG_PTR high = reinterpret_cast<ULONG_PTR>(first), low = reinterpret_cast<ULONG_PTR>(second);
    const ULONG_PTR last = reinterpret_cast<ULONG_PTR>(system.lpMaximumApplicationAddress);
    const bool ordered = low >= kGranularity && low < high && high <= last && last - high >= kGranularity - 1 &&
                         low % kGranularity == 0 && high % kGranularity == 0;
    const bool freed = first && VirtualFree(first, 0, MEM_RELEASE);
    return second && VirtualFree(second, 0, MEM_RELEASE) && freed && ordered;
}

static bool fixed_reuse() {
    auto* p = static_cast<BYTE*>(VirtualAlloc(nullptr, kPage, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!p) return false;
    p[0] = 1;
    p[kPage - 1] = 2;
    const bool busy = rejected(p, kPage);
    if (!VirtualFree(p, 0, MEM_RELEASE)) return false;
    MEMORY_BASIC_INFORMATION m{};
    const bool vacant = VirtualQuery(p, &m, sizeof m) && m.State == MEM_FREE && m.RegionSize >= kPage;
    auto* again = static_cast<BYTE*>(VirtualAlloc(p, kPage, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!again) return false;
    const bool fresh = again == p && again[0] == 0 && again[kPage - 1] == 0;
    return VirtualFree(again, 0, MEM_RELEASE) && busy && vacant && fresh;
}

// Two bytes straddling a page boundary commit both pages and leave their neighbours reserved.
static bool cross_page() {
    auto* base = static_cast<BYTE*>(VirtualAlloc(nullptr, 4 * kPage, MEM_RESERVE, PAGE_NOACCESS));
    if (!base) return false;
    auto region = [base](SIZE_T page, SIZE_T count, DWORD state) {
        MEMORY_BASIC_INFORMATION m{};
        BYTE* at = base + page * kPage;
        return VirtualQuery(at, &m, sizeof m) && m.AllocationBase == base && m.BaseAddress == at &&
               m.RegionSize == count * kPage && m.State == state && (state != MEM_COMMIT || m.Protect == PAGE_READWRITE);
    };
    // Crossing the end of the reservation must fail without committing even the last page.
    const bool right = !VirtualAlloc(base + 4 * kPage - 1, 2, MEM_COMMIT, PAGE_READWRITE) &&
                       VirtualAlloc(base + 2 * kPage - 1, 2, MEM_COMMIT, PAGE_READWRITE) == base + kPage &&
                       region(0, 1, MEM_RESERVE) && region(1, 2, MEM_COMMIT) && region(3, 1, MEM_RESERVE);
    return VirtualFree(base, 0, MEM_RELEASE) && right;
}

// PocketNT discards large private resets immediately. One byte in each neighbouring page is also in the request.
static bool reset_pages() {
    constexpr SIZE_T size = 1 << 20;
    auto* base = static_cast<BYTE*>(VirtualAlloc(nullptr, size + 2 * kPage, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!base) return false;
    BYTE* data = base + kPage;
    data[-1] = 1;
    data[0] = data[size - 1] = 2;
    data[size] = 3;
    MEMORY_BASIC_INFORMATION m{};
    DWORD old;
    const bool right = VirtualAlloc(data - 1, size + 2, MEM_RESET, PAGE_READWRITE) &&
                       data[-1] == 1 && data[0] == 0 && data[size - 1] == 0 && data[size] == 3 &&
                       VirtualQuery(data, &m, sizeof m) && m.State == MEM_COMMIT && m.Protect == PAGE_READWRITE &&
                       !VirtualAlloc(data, kPage, MEM_RESET_UNDO, PAGE_READWRITE) &&
                       VirtualProtect(data + size - kPage, kPage, PAGE_READONLY, &old) &&
                       !VirtualAlloc(data + size - kPage, kPage, MEM_RESET_UNDO, PAGE_READWRITE);
    return VirtualFree(base, 0, MEM_RELEASE) && right;
}

int main() {
    bool available = true;
#if defined(__i386__)
    void* preferred = reinterpret_cast<void*>(0x10000000);
    void* view = VirtualAlloc(preferred, 0x300000, MEM_RESERVE, PAGE_NOACCESS);
    available = view == preferred;
    if (view) VirtualFree(view, 0, MEM_RELEASE);
    MEMORY_BASIC_INFORMATION info{};
    available = available && VirtualQuery(GetModuleHandleW(L"kernel32.dll"), &info, sizeof(info)) &&
                info.Type == MEM_IMAGE && reinterpret_cast<ULONG_PTR>(info.AllocationBase) < 0x7fff0000;
#endif
    const bool keyboard = GetKeyboardType(0) == 4 && GetKeyboardType(1) == 0 && GetKeyboardType(2) == 12;
    std::printf("legacy base %s, enhanced keyboard %s\n", available ? "available" : "busy", keyboard ? "ok" : "missing");
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const bool limits = address_limits(system), descending = top_down(system), reuse = fixed_reuse(), pages = cross_page();
    std::printf("address limits %d, top down %d, fixed reuse %d, cross-page commit %d\n", limits, descending, reuse, pages);
    const bool reset = reset_pages();
    if (!reset) std::puts("large private reset failed");
    return available && keyboard && limits && descending && reuse && pages && reset ? 0 : 1;
}
