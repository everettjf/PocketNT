#include <cassert>

#include "../../kernel/src/win32k/dcomp.cpp"

// Exercise the private compositor without bringing up a Windows session.
pn::SyscallRegistration::SyscallRegistration(const char*, pn::Handler) {}

using namespace pn;
using namespace pn::win32k;

// Reference: always clear a scratch image, draw with put(), and find differences pixel by pixel.
static void check(Canvas cv, bool direct, bool all = false) {
    assert((direct_frame(cv) != nullptr) == direct);
    std::vector<u32> expected(size_t(cv.w) * cv.h, 0xABCDEF);
    std::vector<u32> old = expected, sheet;
    Canvas ref = cv;
    std::vector<u32> pixels(expected.size());
    ref.px = pixels.data();
    for (const Picture& p : ref.all) put(ref, p);
    Rect damage;
    for (i32 y = cv.part.top; y < cv.part.bottom; ++y) {
        for (i32 x = cv.part.left; x < cv.part.right; ++x) {
            const size_t i = size_t(y) * cv.w + x;
            expected[i] = pixels[i];
            if ((x + y) % 5 != 1) old[i] = pixels[i];
            if (all || old[i] != expected[i]) damage = unite(damage, {x, y, x + 1, y + 1});
        }
    }
    Rect r = draw_overlay(cv, sheet, old.data(), all);
    assert(old == expected);
    assert(r.empty() ? damage.empty() : r.left == damage.left && r.top == damage.top && r.right == damage.right && r.bottom == damage.bottom);
    assert(draw_overlay(cv, sheet, old.data(), false).empty());
    assert(old == expected);
    if (direct || cv.part.empty()) assert(sheet.empty() && cv.line.empty() && cv.column.empty());
}

int main() {
    auto f = std::make_shared<Frame>();
    f->width = 13;
    f->height = 7;
    for (u32 i = 0; i < 91; ++i) f->pixels.push_back(i % 3 ? 0xFF000000 | i : i ? 0x80203040 : 0);
    Canvas cv{nullptr, 11, 7, 0};  // frame stride differs from the overlay's
    cv.part = {0, 0, 11, 7};
    const Box image{0, 0, 13, 7};
    picture(cv, {.frame = f, .from = image, .to = image, .clip = image});
    check(cv, true, true);
    check(cv, true);
    cv.part = {2, 1, 10, 6};
    check(cv, true);
    Picture original = cv.all[0];
    cv.all[0].at.left = 3;  // a formerly visible column must clear
    check(cv, false);
    cv.all[0] = original;
    cv.all[0].m.x = 1;
    check(cv, false);
    cv.all[0] = original;
    cv.all[0].to.r = 10;
    check(cv, false);
    cv.all[0] = original;
    cv.all[0].opacity = .5f;
    check(cv, false);
    cv.all[0] = original;
    f->opaque = true;
    check(cv, false);
    f->opaque = false;
    f->live = reinterpret_cast<const u8*>(f->pixels.data());
    f->pitch = 13 * 4;
    check(cv, false);
    f->live = nullptr;
    cv.all.push_back(original);
    check(cv, false);
    cv.all.clear();
    check(cv, false);
    cv.part = {};
    check(cv, false);
}
