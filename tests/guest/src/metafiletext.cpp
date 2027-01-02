// Text in an enhanced metafile: played, it is there, where and as large as it was drawn, and so is what comes after it. And what GetObject says
// of a font, which is where a metafile has its fonts from.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static DWORD *pixels;

static int least(int a, int b) { return a < b ? a : b; }
static int most(int a, int b) { return a > b ? a : b; }

// Where something is; then the picture is white again.
static RECT where() {
    GdiFlush();
    RECT r = {999, 999, -1, -1};
    for (int y = 0; y < 300; y++)
        for (int x = 0; x < 400; x++) {
            if ((pixels[y * 400 + x] & 0xffffff) != 0xffffff) {
                r.left = least(r.left, x);
                r.right = most(r.right, x);
                r.top = least(r.top, y);
                r.bottom = most(r.bottom, y);
            }
            pixels[y * 400 + x] = 0xffffff;
        }
    return r;
}

// The same things into a metafile and, larger and elsewhere, without one.
static void draw(HDC dc, int k, int by, int x, int y) {
    const int angle = k == 5 ? 900 : k == 6 ? 2700 : 0;
    HFONT f = CreateFontW(-24 * by, 0, angle, angle, 400, 0, 0, 0, 0, 0, 0, k == 1 ? NONANTIALIASED_QUALITY : ANTIALIASED_QUALITY, 0, L"Arial");
    HGDIOBJ old = SelectObject(dc, f);
    const INT dx[4] = {24 * by, 24 * by, 24 * by, 24 * by};
    const RECT r = {x + 8 * by, y + 16 * by, x + 104 * by, y + 64 * by};
    const wchar_t *text = L"HHHH";
    SetBkMode(dc, TRANSPARENT);
    SetTextAlign(dc, k == 4 ? TA_BASELINE : TA_TOP);
    switch (k) {
    case 0: case 7: TextOutW(dc, x + 16 * by, y + 32 * by, text, 4); break;
    case 1: TextOutA(dc, x + 16 * by, y + 32 * by, "HHHH", 4); break;
    case 2: ExtTextOutW(dc, x + 16 * by, y + 32 * by, 0, nullptr, text, 4, dx); break;
    case 3: SetBkColor(dc, RGB(255, 200, 0)); ExtTextOutW(dc, x + 16 * by, y + 32 * by, ETO_OPAQUE | ETO_CLIPPED, &r, text, 4, nullptr); break;
    case 4: TextOutW(dc, x + 16 * by, y + 64 * by, text, 4); break;
    case 5: TextOutW(dc, x + 48 * by, y + 104 * by, text, 4); break;
    case 6: TextOutW(dc, x + 72 * by, y + 16 * by, text, 4); break;
    }
    if (k == 7) Rectangle(dc, x + 64 * by, y + 72 * by, x + 112 * by, y + 112 * by);
    DeleteObject(SelectObject(dc, old));
}

static int CALLBACK angles(HDC, HANDLETABLE *, const ENHMETARECORD *r, int, LPARAM) {
    if (r->iType == EMR_EXTCREATEFONTINDIRECTW) {
        const LOGFONTW &l = ((const EMREXTCREATEFONTINDIRECTW *)r)->elfw.elfLogFont;
        printf(" font: %ld high, angle %ld, quality %d, %ls;", l.lfHeight, l.lfEscapement, l.lfQuality, l.lfFaceName);
    }
    return 1;
}

static void font(const char *name, HFONT f) {
    ENUMLOGFONTEXDVW e;
    memset(&e, 0xcc, sizeof e);
    const int n = GetObjectW(f, sizeof(LOGFONTW), &e);
    const LOGFONTW &l = e.elfEnumLogfontEx.elfLogFont;
    printf("%s: %d of %d bytes: %ld %ld, angles %ld %ld, %ld, %d %d %d, %d, %d %d %d %d, %ls\n", name, n, GetObjectW(f, 0, nullptr), l.lfHeight, l.lfWidth, l.lfEscapement,
           l.lfOrientation, l.lfWeight, l.lfItalic, l.lfUnderline, l.lfStrikeOut, l.lfCharSet, l.lfOutPrecision, l.lfClipPrecision, l.lfQuality, l.lfPitchAndFamily, l.lfFaceName);
    const int all = GetObjectW(f, sizeof e, &e), more = GetObjectW(f, 2 * sizeof e, &e);
    printf("  long: %d, %d, \"%ls\", \"%ls\", \"%ls\"\n", all, more, e.elfEnumLogfontEx.elfFullName, e.elfEnumLogfontEx.elfStyle, e.elfEnumLogfontEx.elfScript);
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), 400, -300, 1, 32, BI_RGB};
    SelectObject(dc, CreateDIBSection(dc, &bi, 0, (void **)&pixels, nullptr, 0));
    where();
    const char *names[] = {"text", "ANSI", "with widths", "on a colour", "on its baseline", "upwards", "downwards", "and a square after it"};
    for (int k = 0; k < 8; k++) {
        HDC em = CreateEnhMetaFileW(dc, nullptr, nullptr, nullptr);
        HGDIOBJ pen = SelectObject(em, GetStockObject(WHITE_PEN));
        Rectangle(em, 0, 0, 121, 121);  // nothing to see, but the picture is as large everywhere
        SelectObject(em, pen);
        draw(em, k, 1, 0, 0);
        HENHMETAFILE m = CloseEnhMetaFile(em);
        printf("%s:", names[k]);
        EnumEnhMetaFile(nullptr, m, angles, nullptr, nullptr);
        const struct { const char *name; int by, x, y; } sizes[] = {{"as it was", 1, 0, 0}, {"elsewhere", 1, 160, 80}, {"twice as large", 2, 0, 0}};
        for (auto &s : sizes) {
            if (s.by > 1 && k == 7) continue;
            const RECT to = {s.x, s.y, s.x + 121 * s.by, s.y + 121 * s.by};
            draw(dc, k, s.by, s.x, s.y);
            const RECT drawn = where();
            const BOOL ok = PlayEnhMetaFile(dc, m, &to);
            const RECT played = where();
            const int off = most(most(abs(drawn.left - played.left), abs(drawn.right - played.right)), most(abs(drawn.top - played.top), abs(drawn.bottom - played.bottom)));
            printf(" %s: %s%s;", s.name, ok ? "" : "failed, ", played.right < 0 ? "nothing" : off <= 3 * s.by ? "as drawn" : "not as drawn");
        }
        printf("\n");
        DeleteEnhMetaFile(m);
    }
    LOGFONTW l = {-20, 7, 900, 450, 650, 1, 1, 1, 161, 3, 2, 5, 0x22, L"Arial"};
    font("all given", CreateFontIndirectW(&l));
    l = {-20, 7, 4000, -450, 1200, 2, 3, 255, 1, 99, 0x92, 77, 0xff, L"No such font"};
    font("odd ones", CreateFontIndirectW(&l));
    font("none given", CreateFontW(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, nullptr));
    ENUMLOGFONTEXDVW e = {};
    e.elfEnumLogfontEx.elfLogFont = {-30, 0, 100, 200, 700, 0, 0, 0, 0, 0, 0, 0, 0, L"Arial"};
    lstrcpyW(e.elfEnumLogfontEx.elfFullName, L"Full");
    lstrcpyW(e.elfEnumLogfontEx.elfStyle, L"Style");
    lstrcpyW(e.elfEnumLogfontEx.elfScript, L"Script");
    e.elfDesignVector.dvReserved = STAMP_DESIGNVECTOR;
    font("with names", CreateFontIndirectExW(&e));
    LOGFONTA a = {};
    const int n = GetObjectA(CreateFontIndirectW(&l), sizeof a, &a);
    printf("ANSI: %d bytes, angle %ld, quality %d, %s\n", n, a.lfEscapement, a.lfQuality, a.lfFaceName);
    return 0;
}
