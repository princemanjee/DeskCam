// What src/core has on every system. The part for Windows is in core_windows_tests.cpp.
#include "check.h"
#include "core/about.h"
#include "core/crop.h"
#include "core/geometry.h"

#include <fstream>
#include <optional>
#include <string>

using namespace deskcam;

namespace {
constexpr Size k720{ 1280, 720 };
}

// About

TEST(about_says_what_the_document_says)
{
    std::ifstream file(DESKCAM_ABOUT);
    bool text = false, page = false;
    for (std::string line; std::getline(file, line);) {
        if (line.ends_with('\r')) line.pop_back();
        text |= line == kAboutText;
        page |= line == "<" + std::string(kAboutPage) + ">";
    }
    CHECK(text);
    CHECK(page);
}

// Geometry

TEST(same_aspect_fills_the_frame)
{
    CHECK(FitRect({ 1920, 1080 }, k720) == (Rect{ 0, 0, 1280, 720 }));
}

TEST(tall_source_gets_bars_left_and_right)
{
    CHECK(FitRect({ 500, 1000 }, k720) == (Rect{ 460, 0, 360, 720 }));
}

TEST(wide_source_gets_bars_above_and_below)
{
    CHECK(FitRect({ 2000, 500 }, k720) == (Rect{ 0, 200, 1280, 320 }));
}

TEST(small_source_is_scaled_up)
{
    CHECK(FitRect({ 160, 90 }, k720) == (Rect{ 0, 0, 1280, 720 }));
}

TEST(fit_is_even_and_inside_for_any_source)
{
    // NV12 stores colour for 2x2 blocks, so odd edges would bleed colour into the bars.
    for (uint32_t w = 1; w < 4000; w += 37)
        for (uint32_t h = 1; h < 4000; h += 41) {
            auto r = FitRect({ w, h }, k720);
            CHECK(r.x % 2 == 0 && r.y % 2 == 0 && r.width % 2 == 0 && r.height % 2 == 0);
            CHECK(r.width >= 2 && r.height >= 2);
            CHECK(r.x + r.width <= 1280 && r.y + r.height <= 720);
        }
}

TEST(empty_source_gives_empty_rect)
{
    CHECK(FitRect({ 0, 100 }, k720) == (Rect{}));
}

// Leaving out the title bar

namespace {
constexpr Insets kNormal{ 1, 31, 1, 1 }, kMaximised{ 0, 23, 0, 0 };
constexpr WindowShape kSmall{ { 800, 600 }, kNormal }, kLarge{ { 4096, 2112 }, kMaximised };
}

TEST(crop_leaves_the_insets_out)
{
    CHECK(CropRect({ 800, 600 }, kNormal) == (Rect{ 1, 31, 798, 568 }));
    CHECK(CropRect({ 800, 600 }, {}) == (Rect{ 0, 0, 800, 600 }));
}

TEST(crop_of_a_window_that_is_all_title_bar_is_empty)
{
    CHECK(CropRect({ 160, 31 }, kNormal) == (Rect{}));
    CHECK(CropRect({ 2, 600 }, kNormal) == (Rect{}));
}

TEST(nothing_is_shown_before_the_window_is_measured)
{
    FrameCropper c;
    CHECK(CropRect({ 800, 600 }, c.For({ 800, 600 }, std::nullopt, true, 1)) == (Rect{}));
}

TEST(a_minimised_window_keeps_its_crop)
{
    FrameCropper c;
    c.For(kSmall.size, kSmall, true, 1);
    CHECK(c.For(kSmall.size, std::nullopt, true, 2) == kNormal);
}

TEST(a_late_frame_is_cropped_by_the_shape_it_shows)
{
    FrameCropper c;
    CHECK(c.For(kSmall.size, kSmall, true, 1) == kNormal);
    CHECK(c.For(kSmall.size, kLarge, false, 2) == kNormal); // Maximised on the desktop, not yet in the frame.
    CHECK(c.For(kLarge.size, kLarge, false, 3) == (Insets{ 1, 31, 1, 1 })); // The new size may still be drawn in the old way.
    CHECK(c.For(kLarge.size, kLarge, true, 4) == kMaximised);
}

TEST(insets_hold_through_a_live_resize)
{
    FrameCropper c;
    c.For({ 800, 600 }, kSmall, true, 1);
    CHECK(c.For({ 810, 600 }, WindowShape{ { 830, 600 }, kNormal }, false, 2) == kNormal);
}

TEST(a_frame_between_two_shapes_never_shows_the_title_bar)
{
    // Maximised in the middle of a resize: this frame has neither size.
    FrameCropper c;
    c.For(kSmall.size, kSmall, true, 1);
    CHECK_EQ(c.For({ 810, 600 }, kLarge, false, 2).top, kNormal.top);
    c.For(kLarge.size, kLarge, true, 3);
    CHECK_EQ(c.For({ 810, 600 }, kSmall, false, 4).top, kNormal.top);
}

TEST(a_restored_frame_that_comes_before_the_window_is_known_never_shows_the_title_bar)
{
    FrameCropper c;
    c.For(kSmall.size, kSmall, true, 1);
    c.For(kLarge.size, kLarge, true, 2);
    CHECK_EQ(c.For(kSmall.size, kLarge, false, 3).top, kNormal.top);
    CHECK_EQ(c.For(kSmall.size, std::nullopt, false, 4).top, kNormal.top);
    c.For(kLarge.size, kLarge, true, 5);
    CHECK(c.For(kLarge.size, std::nullopt, true, 6) == kMaximised);
}

TEST(a_new_scale_at_the_same_size_is_followed)
{
    FrameCropper c;
    c.For(kSmall.size, kSmall, true, 1);
    const Insets larger{ 1, 46, 1, 1 };
    CHECK(c.For(kSmall.size, WindowShape{ kSmall.size, larger }, true, 2) == larger);
}

TEST(a_window_captured_at_another_scale_gets_scaled_insets)
{
    // Windows stretches old apps on a scaled monitor: 1200 x 900 on the desktop, 800 x 600 in the frame.
    const WindowShape stretched{ { 1200, 900 }, { 2, 46, 2, 2 } };
    FrameCropper c;
    c.For({ 800, 600 }, stretched, true, 1000);
    CHECK(c.For({ 800, 600 }, stretched, true, 2000) == (Insets{ 2, 31, 2, 2 }));
}

int main() { return check::RunAll(); }
