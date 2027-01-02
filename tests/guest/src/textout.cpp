// PolyTextOut draws what as many calls of ExtTextOut do. And where the current position is after text with TA_UPDATECP: left of it, right of it,
// around it, turned, scaled, mirrored. And the space that SetTextCharacterExtra and SetTextJustification put between characters.
#include <windows.h>
#include <stdio.h>
#include <string.h>

static DWORD *pixels, kept[300 * 200];
static HDC dc;

static void clean() {
    GdiFlush();
    for (int i = 0; i < 300 * 200; i++) pixels[i] = 0xffffff;
}

static int drawn() {
    GdiFlush();
    int n = 0;
    for (int i = 0; i < 300 * 200; i++) n += (pixels[i] & 0xffffff) != 0xffffff;
    return n;
}

static void poly(const char *name, const POLYTEXTW *p, int n) {
    POINT a, b;
    clean();
    MoveToEx(dc, 100, 50, nullptr);
    for (int i = 0; i < n; i++) ExtTextOutW(dc, p[i].x, p[i].y, p[i].uiFlags, &p[i].rcl, p[i].lpstr, p[i].n, p[i].pdx);
    const int there = drawn();
    GetCurrentPositionEx(dc, &a);
    memcpy(kept, pixels, sizeof kept);
    clean();
    MoveToEx(dc, 100, 50, nullptr);
    SetLastError(0);
    const BOOL ok = PolyTextOutW(dc, p, n);
    GdiFlush();
    GetCurrentPositionEx(dc, &b);
    printf("%s: %d, error %lu, %s, position %s%s\n", name, ok, ok ? 0 : GetLastError(), memcmp(kept, pixels, sizeof kept) ? "other than one by one" : "as one by one",
           a.x == b.x && a.y == b.y ? "too" : "not", there ? "" : ", nothing to see");
}

// How far the position went, in widths of the text: to the right and down.
static void moved(const char *name, UINT align, const wchar_t *s, int n, UINT flags = 0, const INT *dx = nullptr, double width = 0) {
    POINT p;
    SIZE z;
    GetTextExtentPoint32W(dc, s, n, &z);
    if (!width) width = z.cx ? z.cx : 1;
    SetTextAlign(dc, align | TA_UPDATECP);
    MoveToEx(dc, 100, 50, nullptr);
    const RECT r = {0, 0, 1, 1};
    const BOOL ok = ExtTextOutW(dc, 7, 7, flags, &r, s, n, dx);
    GetCurrentPositionEx(dc, &p);
    const double x = (p.x - 100) / width, y = (p.y - 50) / width;
    printf(" %s %d:%d,%d;", name, ok, (int)(x * 20 + (x < 0 ? -.5 : .5)) * 5, (int)(y * 20 + (y < 0 ? -.5 : .5)) * 5);
}

static void all(const char *name, const wchar_t *s, int n, UINT flags = 0, const INT *dx = nullptr, double width = 0) {
    printf("%s:", name);
    moved("left", TA_LEFT, s, n, flags, dx, width);
    moved("right", TA_RIGHT, s, n, flags, dx, width);
    moved("centre", TA_CENTER, s, n, flags, dx, width);
    moved("right, baseline", TA_RIGHT | TA_BASELINE, s, n, flags, dx, width);
    printf("\n");
}

// Text with the space that is set: how wide it is, how much of it is within 70, where the position goes, and whether it is drawn as with the
// widths that it says.
static void spaced(const char *name, int extra, int more, int breaks, const wchar_t *s, const INT *dx = nullptr) {
    const int n = lstrlenW(s);
    SIZE z, e;
    INT at[12], all[12], fit = -1, whole;
    for (int i = 0; i < 12; i++) at[i] = -99;
    SetTextCharacterExtra(dc, extra);
    SetTextJustification(dc, more, breaks);
    GetTextExtentPoint32W(dc, s, n, &z);
    GetTextExtentExPointW(dc, s, n, 70, &fit, at, &e);
    printf("%s: %ld, %ld, within 70: %d at", name, z.cx, e.cx, fit);
    for (int i = 0; i <= n; i++)
        if (at[i] != -99) printf(" %d", at[i]);
    GetTextExtentExPointW(dc, s, n, 10000, &whole, all, &e);
    SetTextAlign(dc, TA_RIGHT | TA_UPDATECP);
    clean();
    MoveToEx(dc, 290, 50, nullptr);
    ExtTextOutW(dc, 0, 0, 0, nullptr, s, n, dx);
    GdiFlush();
    memcpy(kept, pixels, sizeof kept);
    POINT p;
    GetCurrentPositionEx(dc, &p);
    printf("; position %ld", p.x - 290);
    SetTextCharacterExtra(dc, 0);
    SetTextJustification(dc, 0, 0);
    for (int i = n - 1; i > 0; i--) all[i] -= all[i - 1];
    clean();
    MoveToEx(dc, 290, 50, nullptr);
    ExtTextOutW(dc, 0, 0, 0, nullptr, s, n, all);
    GdiFlush();
    // A third of a point: Windows may put a character one point beside.
    printf(", %s\n", dx ? "widths given" : breaks == 3 ? "in thirds" : memcmp(kept, pixels, sizeof kept) ? "drawn otherwise" : "drawn so");
}

static int CALLBACK record(HDC, HANDLETABLE *, const ENHMETARECORD *r, int, LPARAM) { return printf(" %lu", r->iType); }

static HFONT arial(int angle) { return CreateFontW(-40, 0, angle, angle, 400, 0, 0, 0, 0, 0, 0, 0, 0, L"Arial"); }

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), 300, -200, 1, 32, BI_RGB};
    HGDIOBJ old = SelectObject(dc, CreateDIBSection(dc, &bi, 0, (void **)&pixels, nullptr, 0));
    SelectObject(dc, arial(0));

    printf("The position, in hundredths of the width:\n");
    const wchar_t *s = L"HHHHHHHH";
    all("text", s, 8);
    all("nothing", s, 0);
    all("outside the clip", s, 8, ETO_CLIPPED);
    const INT dx[8] = {30, 30, 30, 30, 30, 30, 30, 30}, pdy[16] = {30, 5, 30, 5, 30, 5, 30, 5, 30, 5, 30, 5, 30, 5, 30, 5};
    all("with widths", s, 8, 0, dx, 240);
    all("with widths and heights", s, 8, ETO_PDY, pdy, 240);
    SetTextCharacterExtra(dc, 20);
    all("with more between", s, 8);
    SetTextCharacterExtra(dc, 0);
    SelectObject(dc, arial(900));
    all("upwards", s, 8);
    SelectObject(dc, arial(450));
    all("slanting", s, 8);
    all("slanting, with widths", s, 8, 0, dx, 240);
    SelectObject(dc, arial(0));
    SetGraphicsMode(dc, GM_ADVANCED);
    XFORM x = {2, 0, 0, 2, 0, 0};
    SetWorldTransform(dc, &x);
    all("twice as large", s, 8);
    x = {0, 1, -1, 0, 0, 0};
    SetWorldTransform(dc, &x);
    all("turned by the world", s, 8);
    ModifyWorldTransform(dc, nullptr, MWT_IDENTITY);
    SetGraphicsMode(dc, GM_COMPATIBLE);
    SetLayout(dc, LAYOUT_RTL);
    all("from the right", s, 8);
    SetLayout(dc, 0);

    printf("Space between characters, 24 pixels high:\n");
    HGDIOBJ large = SelectObject(dc, CreateFontW(-24, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, L"Arial"));
    SetBkMode(dc, TRANSPARENT);
    s = L"HH H H";
    spaced("none", 0, 0, 0, s);
    spaced("10 more", 10, 0, 0, s);
    spaced("5 less", -5, 0, 0, s);
    spaced("7 less, as wide as a space", -7, 0, 0, s);
    spaced("30 less, more than there is", -30, 0, 0, s);
    spaced("20 in two spaces", 0, 20, 2, s);
    spaced("7 in three, and there are two", 0, 7, 3, s);
    spaced("5 in two, and there are four", 0, 5, 2, L"H   H H");
    spaced("6 less in two", 0, -6, 2, s);
    spaced("40 less in two", 0, -40, 2, s);
    spaced("20 in none", 0, 20, 0, s);
    spaced("both", 10, 20, 2, s);
    spaced("10 more, widths", 10, 20, 2, s, dx);
    spaced("10 less, widths", -10, 20, 2, s, dx);
    SetGraphicsMode(dc, GM_ADVANCED);
    spaced("10 more, widths, GM_ADVANCED", 10, 20, 2, s, dx);
    SetGraphicsMode(dc, GM_COMPATIBLE);
    SelectObject(dc, large);
    SetBkMode(dc, OPAQUE);

    printf("PolyTextOut:\n");
    SetTextAlign(dc, TA_LEFT);
    INT wide[2] = {40, 40};
    POLYTEXTW p[4] = {{5, 5, 2, L"ab", 0, {0, 0, 0, 0}, nullptr}, {5, 50, 2, L"cd", ETO_OPAQUE, {100, 50, 200, 90}, nullptr},
                      {5, 100, 2, L"ef", ETO_CLIPPED, {0, 100, 30, 120}, wide}, {0, 0, 0, L"", ETO_OPAQUE, {250, 150, 290, 190}, nullptr}};
    SetBkColor(dc, RGB(255, 200, 0));
    poly("one", p, 1);
    poly("four", p, 4);
    SetBkMode(dc, TRANSPARENT);
    poly("transparent", p, 4);
    SetTextAlign(dc, TA_UPDATECP);
    poly("one after the other", p, 3);
    SetTextAlign(dc, TA_UPDATECP | TA_RIGHT);
    poly("to the left", p, 3);
    SetTextAlign(dc, TA_CENTER);
    poly("around", p, 3);
    SetTextAlign(dc, TA_LEFT);
    poly("none", p, 0);
    clean();
    SetLastError(0);
    BOOL ok = PolyTextOutW(dc, nullptr, 0);
    printf("no list: %d, error %lu\n", ok, ok ? 0 : GetLastError());
    WORD glyphs[2];
    GetGlyphIndicesW(dc, L"ab", 2, glyphs, 0);
    POLYTEXTW g = {5, 5, 2, (const wchar_t *)glyphs, ETO_GLYPH_INDEX, {}, nullptr};
    poly("glyph numbers", &g, 1);
    POLYTEXTA a[2] = {{5, 5, 2, "ab", 0, {}, nullptr}, {5, 50, 2, "cd", ETO_OPAQUE, {100, 50, 200, 90}, nullptr}};
    clean();
    for (int i = 0; i < 2; i++) ExtTextOutA(dc, a[i].x, a[i].y, a[i].uiFlags, &a[i].rcl, a[i].lpstr, a[i].n, a[i].pdx);
    GdiFlush();
    memcpy(kept, pixels, sizeof kept);
    clean();
    ok = PolyTextOutA(dc, a, 2);
    GdiFlush();
    printf("ANSI: %d, %s\n", ok, memcmp(kept, pixels, sizeof kept) ? "other than one by one" : "as one by one");

    HDC m = CreateEnhMetaFileW(dc, nullptr, nullptr, nullptr);
    ok = PolyTextOutW(m, p, 4);
    HENHMETAFILE f = CloseEnhMetaFile(m);
    printf("in a metafile: %d, records", ok);
    EnumEnhMetaFile(nullptr, f, record, nullptr, nullptr);
    DeleteEnhMetaFile(f);
    printf("\n");
    DeleteObject(SelectObject(dc, old));
    DeleteDC(dc);
    ok = PolyTextOutW(dc, p, 1);
    printf("a device that is gone: %d\n", ok);
    return 0;
}
