// Icons that a program makes and destroys leave nothing behind: Windows takes the bitmaps that they are made of.
#include <windows.h>
#include <shellapi.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

static DWORD count() { return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS); }

template <class F>
static void often(const char* what, F f) {
    const bool first = f();
    const DWORD before = count();
    for (int i = 0; i < 50; ++i) f();
    const DWORD after = count();
    printf("%s: %s, %s\n", what, first ? "done" : "failed", after < before + 10 ? "nothing stays" : "bitmaps stay");
}

static HICON from_file(int size) {
    HICON icon = nullptr;
    UINT id;
    PrivateExtractIconsW(L"C:\\Windows\\System32\\shell32.dll", 3, size, size, &icon, &id, 1, 0);
    return icon;
}

int main() {
    HBITMAP one = CreateBitmap(16, 16, 1, 1, nullptr);
    const DWORD with = count();
    DeleteObject(one);
    printf("a bitmap counts: %s\n", count() == with - 1 ? "yes" : "no");

    often("a large icon of a file", [] {
        HICON i = from_file(256);
        return i && DestroyIcon(i);
    });
    HICON icon = from_file(48);
    often("a copy", [&] {
        HICON i = CopyIcon(icon);
        return i && DestroyIcon(i);
    });
    often("a copy of another size", [&] {
        HICON i = static_cast<HICON>(CopyImage(icon, IMAGE_ICON, 20, 20, 0));
        return i && DestroyIcon(i);
    });
    often("one of bitmaps", [&] {
        ICONINFO info;
        if (!GetIconInfo(icon, &info)) return false;
        HICON i = CreateIconIndirect(&info);
        // These are the program's own, and still there.
        const bool own = DeleteObject(info.hbmColor) && DeleteObject(info.hbmMask);
        return own && i && DestroyIcon(i);
    });
    often("a cursor", [] {
        BYTE a[128], x[128];
        FillMemory(a, sizeof a, 0xFF);
        ZeroMemory(x, sizeof x);
        HCURSOR c = CreateCursor(nullptr, 1, 1, 32, 32, a, x);
        return c && DestroyCursor(c);
    });
    often("drawn", [&] {
        HDC dc = GetDC(nullptr), mem = CreateCompatibleDC(dc);
        HBITMAP b = CreateCompatibleBitmap(dc, 48, 48);
        HGDIOBJ old = SelectObject(mem, b);
        const bool ok = DrawIconEx(mem, 0, 0, icon, 48, 48, 0, nullptr, DI_NORMAL);
        SelectObject(mem, old);
        DeleteObject(b);
        DeleteDC(mem);
        ReleaseDC(nullptr, dc);
        return ok;
    });
    // The icon is as it was after all that.
    ICONINFO info;
    BITMAP b{};
    GetIconInfo(icon, &info);
    GetObjectW(info.hbmColor, sizeof b, &b);
    printf("the icon: %ldx%ld\n", b.bmWidth, b.bmHeight);
    // One that is loaded small is an icon too, and no cursor with a place that points.
    HMODULE shell = LoadLibraryExW(L"shell32.dll", nullptr, LOAD_LIBRARY_AS_DATAFILE);
    HICON loaded = static_cast<HICON>(LoadImageW(shell, MAKEINTRESOURCEW(4), IMAGE_ICON, 16, 16, 0));
    HICON shared = static_cast<HICON>(LoadImageW(shell, MAKEINTRESOURCEW(4), IMAGE_ICON, 16, 16, LR_SHARED));
    HICON small = static_cast<HICON>(CopyImage(loaded, IMAGE_ICON, 20, 20, LR_COPYFROMRESOURCE));
    HICON copy = static_cast<HICON>(CopyImage(LoadCursorW(nullptr, MAKEINTRESOURCEW(32515)), IMAGE_CURSOR, 0, 0, 0));
    int icons = 0;
    const HICON all[] = {loaded, shared, small};
    for (HICON i : all) {
        ICONINFO of{};
        icons += GetIconInfo(i, &of) && of.fIcon;
    }
    ICONINFO cursor{};
    printf("loaded ones are icons: %d of 3, a copied cursor: %d\n", icons, GetIconInfo(copy, &cursor) ? int(cursor.fIcon) : -1);
    // Programs that record the screen ask for the picture of Windows' own pointers, and draw it.
    for (WORD id : {32512, 32513, 32514, 32646, 32649}) {
        ICONINFO info{};
        const BOOL got = GetIconInfo(LoadCursorW(nullptr, MAKEINTRESOURCEW(id)), &info);
        BITMAP b{};
        // The one for text has no colours, and both halves in its mask.
        const HBITMAP shown = info.hbmColor ? info.hbmColor : info.hbmMask;
        GetObjectW(shown, sizeof b, &b);
        const LONG rows = info.hbmColor ? b.bmHeight : b.bmHeight / 2;
        static DWORD bits[256 * 256];
        int seen = 0;
        if (info.hbmColor && b.bmWidth <= 256 && b.bmHeight <= 256)
            for (LONG n = GetBitmapBits(info.hbmColor, sizeof bits, bits) / 4, i = 0; i < n; ++i) seen += bits[i] >> 24 != 0;
        if (!info.hbmColor && b.bmHeight <= 512) {
            static BYTE mask[256 / 8 * 512];
            GetBitmapBits(shown, sizeof mask, mask);
            for (LONG y = 0; y < rows; ++y)
                for (LONG x = 0; x < b.bmWidth; ++x) seen += !(mask[y * b.bmWidthBytes + x / 8] >> (7 - x % 8) & 1) || (mask[(rows + y) * b.bmWidthBytes + x / 8] >> (7 - x % 8) & 1);
        }
        printf("pointer %u: %d, in colour %s, square %s, something in it %s, points at a corner %s\n", id, got, info.hbmColor ? "yes" : "no", b.bmWidth && b.bmWidth == rows ? "yes" : "no",
               seen > 20 && seen < b.bmWidth * rows ? "yes" : "no", info.xHotspot < 2 && info.yHotspot < 2 ? "yes" : "no");
        DeleteObject(info.hbmColor);
        DeleteObject(info.hbmMask);
    }

    // Animated cursors (.ani / CURSORF_ACON): frames, sequence order, jiffy rates, and stepped drawing.
    using GetCursorFrameInfoFn = HCURSOR(WINAPI*)(HCURSOR, LPCWSTR, DWORD, DWORD*, DWORD*);
    auto frame_info = reinterpret_cast<GetCursorFrameInfoFn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetCursorFrameInfo"));
    {
        HCURSOR busy = LoadCursorFromFileW(L"C:\\Windows\\Cursors\\aero_busy.ani");
        DWORD rate0 = 0, steps = 0;
        HCURSOR f0 = (busy && frame_info) ? frame_info(busy, nullptr, 0, &rate0, &steps) : nullptr;
        bool all_ok = f0 != nullptr && steps > 1 && rate0 > 0;
        for (DWORD s = 0; all_ok && s < steps; ++s) {
            DWORD r = 0, n = 0;
            HCURSOR fh = frame_info(busy, nullptr, s, &r, &n);
            if (!fh || n != steps || r == 0) all_ok = false;
        }
        DWORD r_oob = 999, n_oob = 999;
        const bool oob_null = (busy && frame_info && steps > 1) ? (frame_info(busy, nullptr, steps, &r_oob, &n_oob) == nullptr) : false;
        printf("aero_busy.ani: loaded %s, frames %s, oob null %s\n", busy ? "yes" : "no", all_ok ? "yes" : "no", oob_null ? "yes" : "no");
        if (busy) DestroyCursor(busy);
    }
    often("an animated cursor", [] {
        HCURSOR c = LoadCursorFromFileW(L"C:\\Windows\\Cursors\\aero_busy.ani");
        return c && DestroyCursor(c);
    });
    {
        // Build a synthetic 3-frame, 4-step .ani (seq={0,1,2,1}, rates={6,12,18,24}) and verify frames, rates, hotspots, and DrawIconEx.
        auto make_cur = [](uint16_t hx, uint16_t hy, uint32_t bgra) {
            const uint32_t w = 16, h = 16;
            const uint32_t and_stride = 4, dib_size = 40 + w * h * 4 + and_stride * h;
            std::vector<uint8_t> d(22 + dib_size, 0);
            auto w16 = [&](size_t o, uint16_t v) { std::memcpy(d.data() + o, &v, 2); };
            auto w32 = [&](size_t o, uint32_t v) { std::memcpy(d.data() + o, &v, 4); };
            w16(2, 2); w16(4, 1);  // cursor, 1 image
            d[6] = w; d[7] = h; w16(10, hx); w16(12, hy); w32(14, dib_size); w32(18, 22);
            w32(22, 40); w32(26, w); w32(30, h * 2); w16(34, 1); w16(36, 32);
            for (uint32_t i = 0; i < w * h; ++i) w32(62 + i * 4, bgra);
            return d;
        };
        auto append_chunk = [](std::vector<uint8_t>& dst, const char id[4], const void* body, uint32_t sz) {
            dst.insert(dst.end(), id, id + 4);
            const size_t at = dst.size();
            dst.resize(at + 4);
            std::memcpy(dst.data() + at, &sz, 4);
            const auto* p = static_cast<const uint8_t*>(body);
            dst.insert(dst.end(), p, p + sz);
            if (sz & 1) dst.push_back(0);
        };
        const uint32_t colors[3] = {0xFFFF2020u, 0xFF20FF20u, 0xFF2020FFu};
        const uint16_t hots[3][2] = {{1, 2}, {3, 4}, {5, 6}};
        std::vector<uint8_t> fram = {'f', 'r', 'a', 'm'};
        for (int i = 0; i < 3; ++i) {
            auto cur = make_cur(hots[i][0], hots[i][1], colors[i]);
            append_chunk(fram, "icon", cur.data(), static_cast<uint32_t>(cur.size()));
        }
        uint32_t anih[9] = {36, 3, 4, 16, 16, 32, 1, 6, 3};  // AF_ICON | AF_SEQUENCE
        uint32_t seq[4] = {0, 1, 2, 1};
        uint32_t rates[4] = {6, 12, 18, 24};
        std::vector<uint8_t> riff = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'A', 'C', 'O', 'N'};
        append_chunk(riff, "anih", anih, sizeof anih);
        append_chunk(riff, "rate", rates, sizeof rates);
        append_chunk(riff, "seq ", seq, sizeof seq);
        append_chunk(riff, "LIST", fram.data(), static_cast<uint32_t>(fram.size()));
        uint32_t riff_sz = static_cast<uint32_t>(riff.size() - 8);
        std::memcpy(riff.data() + 4, &riff_sz, 4);

        wchar_t dir[MAX_PATH] = L"", path[MAX_PATH] = L"";
        GetTempPathW(MAX_PATH, dir);
        wsprintfW(path, L"%spnt_ani_test.ani", dir);
        HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD wr = 0;
        if (f != INVALID_HANDLE_VALUE) {
            WriteFile(f, riff.data(), static_cast<DWORD>(riff.size()), &wr, nullptr);
            CloseHandle(f);
        }
        HCURSOR ani = static_cast<HCURSOR>(LoadImageW(nullptr, path, IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE));
        DeleteFileW(path);

        HCURSOR fh[5] = {};
        DWORD fr[4] = {}, fsteps = 0;
        for (DWORD s = 0; s < 4; ++s) {
            DWORD st = 0;
            fh[s] = (ani && frame_info) ? frame_info(ani, nullptr, s, &fr[s], &st) : nullptr;
            if (s == 0) fsteps = st;
        }
        DWORD dummy_r = 0, dummy_s = 0;
        fh[4] = (ani && frame_info) ? frame_info(ani, nullptr, 4, &dummy_r, &dummy_s) : nullptr;
        const bool seq_ok = fh[0] && fh[1] && fh[2] && fh[0] != fh[1] && fh[1] != fh[2] && fh[0] != fh[2] && fh[1] == fh[3] && fh[4] == nullptr;

        // Verify hotspots on each distinct frame handle and DrawIconEx step colors.
        bool hot_ok = true;
        for (int i = 0; i < 3; ++i) {
            ICONINFO ii{};
            if (!fh[i] || !GetIconInfo(fh[i], &ii) || ii.xHotspot != hots[i][0] || ii.yHotspot != hots[i][1]) hot_ok = false;
            DeleteObject(ii.hbmColor);
            DeleteObject(ii.hbmMask);
        }
        char drawn[5] = "????";
        if (ani) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof bi.bmiHeader;
            bi.bmiHeader.biWidth = 16;
            bi.bmiHeader.biHeight = -16;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            uint32_t* px = nullptr;
            HDC dc = CreateCompatibleDC(nullptr);
            HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&px), nullptr, 0);
            HGDIOBJ old = SelectObject(dc, bm);
            for (int s = 0; s < 4; ++s) {
                std::memset(px, 0, 16 * 16 * 4);
                DrawIconEx(dc, 0, 0, ani, 16, 16, s, nullptr, DI_NORMAL);
                const uint32_t c = px[8 * 16 + 8];
                const uint32_t r = (c >> 16) & 255, g = (c >> 8) & 255, b_ch = c & 255;
                drawn[s] = (r > 200 && g < 60 && b_ch < 60) ? 'R' : (g > 200 && r < 60 && b_ch < 60) ? 'G' : (b_ch > 200 && r < 60 && g < 60) ? 'B' : '?';
            }
            SelectObject(dc, old);
            DeleteObject(bm);
            DeleteDC(dc);
            DestroyCursor(ani);
        }
        printf("synthetic .ani: steps %lu, rates %lu %lu %lu %lu, seq %s, hot %s, draw %s\n",
               fsteps, fr[0], fr[1], fr[2], fr[3], seq_ok ? "yes" : "no", hot_ok ? "yes" : "no", drawn);
    }
}
