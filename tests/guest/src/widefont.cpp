// A font with a width of its own (lfWidth), and a world transform that is wider than high: what the metrics say, and how wide letters are drawn.
// The font is made here, without instructions.
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>
#include <vector>

using Bytes = std::vector<BYTE>;

static void put(Bytes& b, std::initializer_list<int> v) { for (int x : v) { b.push_back(BYTE(x >> 8)); b.push_back(BYTE(x)); } }
static void put4(Bytes& b, DWORD v) { put(b, {int(v >> 16), int(v & 0xffff)}); }

struct Point { int x, y, on; };
using Contour = std::vector<Point>;
struct Shape { const char* name; int advance; std::vector<Contour> contours; };

static Bytes glyph(const Shape& s, int& left) {
    Bytes g;
    left = 0;
    if (s.contours.empty()) return g;
    int l = 9999, r = -9999, b = 9999, t = -9999, n = 0;
    for (auto& c : s.contours) for (auto& p : c) l = std::min(l, p.x), r = std::max(r, p.x), b = std::min(b, p.y), t = std::max(t, p.y);
    left = l;
    put(g, {int(s.contours.size()), l, b, r, t});
    for (auto& c : s.contours) put(g, {(n += int(c.size())) - 1});
    put(g, {0});
    for (auto& c : s.contours) for (auto& p : c) g.push_back(BYTE(p.on));
    int at = 0;
    for (auto& c : s.contours) for (auto& p : c) put(g, {p.x - at}), at = p.x;
    at = 0;
    for (auto& c : s.contours) for (auto& p : c) put(g, {p.y - at}), at = p.y;
    return g;
}

static Bytes font(const std::vector<Shape>& shapes, const wchar_t* called, bool sizes) {
    const int n = int(shapes.size());
    Bytes glyf, loca, hmtx, head, hhea, maxp, os2, name, post, cmap;
    for (const Shape& s : shapes) {
        int left;
        const Bytes g = glyph(s, left);
        put4(loca, DWORD(glyf.size()));
        glyf.insert(glyf.end(), g.begin(), g.end());
        while (glyf.size() & 3) glyf.push_back(0);
        put(hmtx, {s.advance, left});
    }
    put4(loca, DWORD(glyf.size()));
    put4(head, 0x10000); put4(head, 0x10000); put4(head, 0); put4(head, 0x5f0f3cf5);
    put(head, {0, 1000, 0, 0, 0, 0, 0, 0, 0, 0, -100, -200, 1000, 1000, 0, 8, 2, 1, 0});
    put4(hhea, 0x10000); put(hhea, {800, -200, 0, 700, -60, 0, 1000, 1, 0, 0, 0, 0, 0, 0, 0, n});
    put4(maxp, 0x10000); put(maxp, {n, 64, 8, 64, 8, 2, 8, 8, 8, 4, 64, 512, 4, 3});
    put(os2, {3, 500, 400, 5, 0, 650, 700, 0, 140, 650, 700, 0, 480, 50, 250, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0x504e, 0x5420, 0x40, 0x21, 0x21 + n - 1,
              800, -200, 0, 800, 250, 0, 1, 0, 0, 500, 700, 0, 0x20, 1});
    put4(post, 0x30000); for (int i = 0; i < 7; i++) put4(post, 0);
    put(cmap, {0, 1, 3, 1, 0, 12, 4, 32, 0, 4, 4, 1, 0, 0x21 + n - 1, 0xffff, 0, 0x21, 0xffff, (1 - 0x21) & 0xffff, 1, 0, 0});
    const wchar_t* names[] = {called, L"Regular", called, called};
    Bytes vdmx;  // for each size how far glyphs go up and down
    put(vdmx, {0, 1, 1, 0x100, 0, 12, 56, 5 * 256 + 60});
    for (int em = 5; em <= 60; em++) put(vdmx, {em, (em * 800 + 500) / 1000, -(em * 250 + 500) / 1000});
    Bytes hdmx;  // how wide glyphs are at 21 and 27 pixels: one more than in proportion
    put(hdmx, {0, 2});
    put4(hdmx, DWORD((n + 2 + 3) & ~3));
    for (int em : {21, 27}) {
        Bytes row{BYTE(em), BYTE(em + 1)};
        for (const Shape& s : shapes) row.push_back(BYTE((s.advance * em + 500) / 1000 + 1));
        row.resize(size_t((n + 2 + 3) & ~3));
        hdmx.insert(hdmx.end(), row.begin(), row.end());
    }
    Bytes text;
    put(name, {0, 4, 6 + 4 * 12});
    for (int i = 0; i < 4; i++) {
        put(name, {3, 1, 0x409, i + 1, 2 * lstrlenW(names[i]), int(text.size())});
        for (const wchar_t* p = names[i]; *p; p++) put(text, {*p});
    }
    name.insert(name.end(), text.begin(), text.end());
    struct Table { const char* tag; const Bytes* data; };
    std::vector<Table> tables{{"OS/2", &os2}, {"cmap", &cmap}, {"glyf", &glyf}, {"head", &head}, {"hhea", &hhea},
                                                               {"hmtx", &hmtx}, {"loca", &loca}, {"maxp", &maxp}, {"name", &name}, {"post", &post}};
    if (sizes) {
        tables.insert(tables.begin() + 5, {"hdmx", &hdmx});
        tables.insert(tables.begin() + 1, {"VDMX", &vdmx});
    }
    const int kTables = int(tables.size());
    Bytes file, all;
    put4(file, 0x10000); put(file, {kTables, 128, 3, kTables * 16 - 128});
    for (auto& t : tables) {
        DWORD sum = 0;
        for (size_t i = 0; i < t.data->size(); i++) sum += DWORD((*t.data)[i]) << (24 - 8 * (i & 3));
        for (int i = 0; i < 4; i++) file.push_back(BYTE(t.tag[i]));
        put4(file, sum); put4(file, DWORD(12 + kTables * 16 + all.size())); put4(file, DWORD(t.data->size()));
        all.insert(all.end(), t.data->begin(), t.data->end());
        while (all.size() & 3) all.push_back(0);
    }
    file.insert(file.end(), all.begin(), all.end());
    return file;
}

static constexpr int kWide = 1200, kHigh = 300;
static DWORD* pixels;
static HDC dc;

static void clear() { std::fill(pixels, pixels + kWide * kHigh, 0xffffff); }

// The box of the pixels that are black, from the point 300, 200: how dark those at an edge are is another matter.
static void ink(const char* what, bool across = false) {
    GdiFlush();
    int l = kWide, t = kHigh, r = -1, b = -1;
    for (int y = 0; y < kHigh; y++)
        for (int x = 0; x < kWide; x++)
            if ((pixels[y * kWide + x] & 0xff) < 0x20) l = std::min(l, x), r = std::max(r, x), t = std::min(t, y), b = std::max(b, y);
    if (r < 0) printf("   %s: nothing\n", what);
    else if (across) printf("   %s: %d wide at %d\n", what, r - l + 1, l - 300);
    else printf("   %s: %d x %d at %d %d\n", what, r - l + 1, b - t + 1, l - 300, t - 200);
}

static void draw(const char* what) {
    char line[60];
    for (auto& [c, name] : {std::pair<const wchar_t*, const char*>{L"!", "box"}, {L"#", "bar"}, {L"!!", "two boxes"}}) {
        clear();
        TextOutW(dc, 300, 200, c, lstrlenW(c));
        sprintf(line, "%s, %s", what, name);
        ink(line, *c == '#');
    }
}

static const wchar_t* face = L"PocketNT Wide";

static HFONT make(int height, int width, int turned = 0, int weight = 400, BOOL italic = FALSE) {
    return CreateFontW(height, width, turned, turned, weight, italic, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, face);
}

static void metrics() {
    TEXTMETRICW t;
    GetTextMetricsW(dc, &t);
    OUTLINETEXTMETRICW o{};
    o.otmSize = sizeof o;
    GetOutlineTextMetricsW(dc, sizeof o, &o);
    int w[3];
    GetCharWidth32W(dc, '!', '#', w);
    SIZE s;
    GetTextExtentPoint32W(dc, L"!\"#", 3, &s);
    printf("   %ld + %ld high, mean %ld, largest %ld; box %ld %ld %ld %ld, subscript %ld %ld %ld %ld; widths %d %d %d, together %ld %ld\n", t.tmAscent, t.tmDescent,
           t.tmAveCharWidth, t.tmMaxCharWidth, o.otmrcFontBox.left, o.otmrcFontBox.top, o.otmrcFontBox.right, o.otmrcFontBox.bottom, o.otmptSubscriptSize.x,
           o.otmptSubscriptSize.y, o.otmptSubscriptOffset.x, o.otmptSubscriptOffset.y, w[0], w[1], w[2], s.cx, s.cy);
}

static void outline(const char* what, const MAT2& m) {
    for (wchar_t c : {L'!', L'#'}) {
        GLYPHMETRICS g{};
        const DWORD n = GetGlyphOutlineW(dc, c, GGO_NATIVE, &g, 0, nullptr, &m);
        printf("   outline%s: %u x %u at %ld %ld, on %d %d (%ld)\n", what, g.gmBlackBoxX, g.gmBlackBoxY, g.gmptGlyphOrigin.x, g.gmptGlyphOrigin.y, g.gmCellIncX, g.gmCellIncY, long(n));
    }
}

int main() {
    const std::vector<Shape> shapes{
        {"missing", 500, {{{0, 0, 1}, {0, 500, 1}, {400, 500, 1}, {400, 0, 1}}}},
        {"box", 520, {{{130, 0, 1}, {130, 600, 1}, {390, 600, 1}, {390, 0, 1}}}},
        {"round", 710, {{{350, -20, 1}, {40, -20, 0}, {40, 340, 1}, {40, 700, 0}, {350, 700, 1}, {660, 700, 0}, {660, 340, 1}, {660, -20, 0}}}},
        {"bar", 1000, {{{0, 300, 1}, {0, 400, 1}, {1000, 400, 1}, {1000, 300, 1}}}},
    };
    Bytes files[] = {font(shapes, L"PocketNT Wide", false), font(shapes, L"PocketNT Sizes", true)};
    HANDLE added[2];
    DWORD count = 0;
    for (int i = 0; i < 2; i++) added[i] = AddFontMemResourceEx(files[i].data(), DWORD(files[i].size()), nullptr, &count);
    dc = CreateCompatibleDC(nullptr);
    const BITMAPINFO bi{{sizeof(BITMAPINFOHEADER), kWide, -kHigh, 1, 32}};
    HGDIOBJ was = SelectObject(dc, CreateDIBSection(dc, &bi, 0, reinterpret_cast<void**>(&pixels), nullptr, 0));
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, TA_BASELINE);
    const MAT2 same{{0, 1}, {}, {}, {0, 1}}, wider{{0, 2}, {}, {}, {0, 1}};
    wchar_t name[32] = L"";
    for (int height : {-20, 22, 23, -50})
        for (int width : {0, 1, 4, 10, 25, -25, 100, 400}) {
            HGDIOBJ old = SelectObject(dc, make(height, width));
            GetTextFaceW(dc, 32, name);
            printf("%ls %d, width %d\n", name, height, width);
            metrics();
            outline("", same);
            if (width == 25) outline(" twice as wide", wider);
            draw("drawn");
            DeleteObject(SelectObject(dc, old));
        }
    face = L"PocketNT Sizes";  // one with tables of its sizes and widths stays as it is with the width that it has anyway
    for (int height : {-27, -31, 22})
        for (int width : {0, 6, 10, 11, 12, 13, 15, 16}) {
            HGDIOBJ old = SelectObject(dc, make(height, width));
            GetTextFaceW(dc, 32, name);
            printf("%ls %d, width %d\n", name, height, width);
            metrics();
            outline("", same);
            DeleteObject(SelectObject(dc, old));
        }
    face = L"PocketNT Wide";
    puts("bold, slanted and turned, width 30");
    for (int i = 0; i < 4; i++) {
        HGDIOBJ old = SelectObject(dc, make(-20, 30, i == 2 ? 900 : i == 3 ? 300 : 0, i == 0 ? 700 : 400, i == 1));
        const char* const names[] = {"bold", "slanted", "turned by 90", "turned by 30"};
        printf("   %s\n", names[i]);
        outline("", same);
        if (!(i & 1)) draw(names[i]);  // the edges of the others are gray
        DeleteObject(SelectObject(dc, old));
    }
    SetGraphicsMode(dc, GM_ADVANCED);
    for (int width : {0, 25})
        for (auto& [x, y] : {std::pair<float, float>{10, 1}, {1, 3}, {5, 2}, {0.5f, 2}}) {
            HGDIOBJ old = SelectObject(dc, make(-20, width));
            const XFORM m{x, 0, 0, y, 300 - 300 * x, 200 - 200 * y};
            SetWorldTransform(dc, &m);
            printf("width %d in a world of %g x %g\n", width, x, y);
            outline("", same);
            draw("drawn");
            ModifyWorldTransform(dc, nullptr, MWT_IDENTITY);
            DeleteObject(SelectObject(dc, old));
        }
    DeleteObject(SelectObject(dc, was));
    DeleteDC(dc);
    for (HANDLE h : added) if (h) RemoveFontMemResourceEx(h);
}
