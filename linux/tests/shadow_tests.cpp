// What is cut from the picture of a window, to the pixel.
#include "../../tests/check.h"
#include "shadow.h"

#include <vector>

using namespace deskcam;

namespace {
// All see-through at first, with bytes after each row that are not part of it and would count as opaque.
struct Desktop {
    explicit Desktop(Size s) : size(s), stride(s.width * 4 + 8), bytes(size_t(stride) * s.height, 255)
    {
        Fill({ 0, 0, s.width, s.height }, 0);
    }

    void Fill(Rect r, uint8_t alpha)
    {
        for (uint32_t y = r.y; y < r.y + r.height; ++y)
            for (uint32_t x = r.x; x < r.x + r.width; ++x) bytes[size_t(y) * stride + x * 4 + 3] = alpha;
    }

    Rect Window(Rect crop) const { return WithoutShadow({ bytes.data(), stride, size }, crop); }

    Size size;
    uint32_t stride;
    std::vector<uint8_t> bytes;
};

std::ostream& operator<<(std::ostream& s, const Rect& r)
{
    return s << r.width << 'x' << r.height << " at " << r.x << ',' << r.y;
}

void CheckRect(Rect got, Rect want, int line)
{
    std::ostringstream text;
    text << "got " << got << ", want " << want;
    if (!(got == want)) check::Fail(__FILE__, line, text.str());
}
}

TEST(the_shadow_is_cut_on_each_side)
{
    Desktop desktop({ 200, 150 });
    desktop.Fill({ 10, 5, 110, 90 }, 254); // Even the darkest shadow lets a little through.
    desktop.Fill({ 21, 12, 80, 60 }, 255);
    CheckRect(desktop.Window({ 10, 5, 110, 90 }), { 21, 12, 80, 60 }, __LINE__);
}

TEST(round_corners_do_not_matter)
{
    Desktop desktop({ 100, 100 });
    desktop.Fill({ 20, 20, 60, 60 }, 255);
    for (const Rect corner : { Rect{ 20, 20, 8, 8 }, { 72, 20, 8, 8 }, { 20, 72, 8, 8 }, { 72, 72, 8, 8 } })
        desktop.Fill(corner, 90);
    CheckRect(desktop.Window({ 0, 0, 100, 100 }), { 20, 20, 60, 60 }, __LINE__);
}

TEST(a_window_without_a_shadow_keeps_every_pixel)
{
    Desktop desktop({ 64, 48 });
    desktop.Fill({ 0, 0, 64, 48 }, 255);
    CheckRect(desktop.Window({ 0, 0, 64, 48 }), { 0, 0, 64, 48 }, __LINE__);
    CheckRect(desktop.Window({ 3, 5, 31, 17 }), { 3, 5, 31, 17 }, __LINE__);
}

TEST(a_line_that_is_see_through_everywhere_cuts_nothing)
{
    Desktop desktop({ 64, 48 });
    CheckRect(desktop.Window({ 0, 0, 64, 48 }), { 0, 0, 64, 48 }, __LINE__);
    desktop.Fill({ 32, 4, 1, 40 }, 255); // Only the line from top to bottom meets something.
    desktop.Fill({ 32, 24, 1, 1 }, 0);
    CheckRect(desktop.Window({ 0, 0, 64, 48 }), { 0, 4, 64, 40 }, __LINE__);
}

TEST(one_pixel_is_enough_and_nothing_is_no_crash)
{
    Desktop desktop({ 9, 7 });
    desktop.Fill({ 4, 3, 1, 1 }, 255);
    CheckRect(desktop.Window({ 0, 0, 9, 7 }), { 4, 3, 1, 1 }, __LINE__);
    CheckRect(desktop.Window({ 8, 6, 1, 1 }), { 8, 6, 1, 1 }, __LINE__);
    CheckRect(desktop.Window({ 0, 0, 0, 0 }), { 0, 0, 0, 0 }, __LINE__);
}

int main(int argc, char** argv) { return check::RunAll(argc > 1 ? argv[1] : ""); }
