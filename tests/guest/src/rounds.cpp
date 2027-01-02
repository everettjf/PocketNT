// Ellipses, rounded rectangles and what wide pens make of them, as pictures: rounds.expected has what Windows 11 draws. The ground is white (.)
// at the left and green (,) at the right, so that the mix modes (SetROP2) have two colours to work on.
#include <windows.h>

#include <cstdio>

enum { W = 24, H = 16 };
static HDC dc;
static DWORD* px;

static void begin(int pen, int style = PS_SOLID, int mode = R2_COPYPEN, DWORD layout = 0) {
    static HGDIOBJ bitmap, line;
    static HBRUSH brush = CreateSolidBrush(RGB(255, 0, 0));
    if (dc) DeleteDC(dc), DeleteObject(bitmap), DeleteObject(line);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
    dc = CreateCompatibleDC(nullptr);
    bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void**>(&px), nullptr, 0);
    line = pen ? CreatePen(style, pen, RGB(0, 0, 255)) : GetStockObject(NULL_PEN);
    SelectObject(dc, bitmap);
    if (layout) SetLayout(dc, layout);
    SelectObject(dc, line);
    SelectObject(dc, brush);
    SetROP2(dc, mode);
    for (int i = 0; i < W * H; ++i) px[i] = i % W < W / 2 ? 0xFFFFFF : 0x00FF00;
}
static void show(const char* what) {
    GdiFlush();
    printf("%s\n", what);
    for (int y = 0; y < H; ++y) {
        char row[W + 1] = {};
        for (int x = 0; x < W; ++x) {
            const DWORD c = px[y * W + x];
            row[x] = "#bgcrmy."[(c >> 23 & 1) * 4 + (c >> 15 & 1) * 2 + (c >> 7 & 1)];
            if (row[x] == 'g') row[x] = ',';
        }
        printf("  %s\n", row);
    }
}
static void region(const char* what, HRGN r) {
    static BYTE data[4096];
    const DWORD size = GetRegionData(r, sizeof data, reinterpret_cast<RGNDATA*>(data));
    const auto* all = reinterpret_cast<const RGNDATA*>(data);
    const auto* q = reinterpret_cast<const RECT*>(all->Buffer);
    printf("%s:", what);
    for (DWORD i = 0; size && i < all->rdh.nCount; ++i) printf(" %ld,%ld-%ld,%ld", q[i].left, q[i].top, q[i].right, q[i].bottom);
    printf("\n");
    DeleteObject(r);
}

int main() {
    begin(1), Ellipse(dc, 2, 2, 20, 13), show("ellipse");
    begin(0), Ellipse(dc, 2, 2, 20, 13), show("ellipse, no pen");
    begin(4), Ellipse(dc, 4, 3, 20, 13), show("ellipse, wide pen");
    begin(3, PS_INSIDEFRAME), Ellipse(dc, 2, 1, 21, 14), show("ellipse, a wide pen inside");
    begin(1), RoundRect(dc, 1, 1, 22, 14, 12, 9), show("rounded rectangle");
    begin(0), RoundRect(dc, 1, 1, 22, 14, 12, 9), show("rounded rectangle, no pen");
    begin(3), RoundRect(dc, 2, 2, 21, 13, 9, 7), show("rounded rectangle, wide pen");
    begin(1), RoundRect(dc, 1, 1, 22, 14, 0, 9), show("rounded rectangle with no width of the corners");
    begin(1, PS_SOLID, R2_XORPEN), Ellipse(dc, 2, 2, 20, 13), show("ellipse, mixed");
    begin(3, PS_SOLID, R2_XORPEN), Chord(dc, 4, 3, 21, 13, 23, 3, 2, 8), show("chord, wide pen, mixed");
    begin(1, PS_SOLID, R2_NOTXORPEN), Arc(dc, 2, 2, 20, 13, 23, 3, 2, 8), show("arc, mixed");
    begin(1, PS_SOLID, R2_XORPEN), BeginPath(dc), RoundRect(dc, 2, 2, 21, 13, 9, 7), EndPath(dc), StrokeAndFillPath(dc), show("path, mixed");
    begin(3, PS_INSIDEFRAME, R2_COPYPEN, LAYOUT_RTL), Ellipse(dc, 3, 1, 22, 14), show("from the right, a wide pen inside");
    region("elliptic region", CreateEllipticRgn(1, 2, 20, 13));
    region("rounded region", CreateRoundRectRgn(0, 0, 30, 20, 10, 8));
}
