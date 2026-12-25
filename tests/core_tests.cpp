// What src/core has on every system. The part for Windows is in core_windows_tests.cpp.
#include "check.h"
#include "core/bit_rate.h"
#include "core/about.h"
#include "core/crop.h"
#include "core/geometry.h"
#include "time_squares.h"

#include <fstream>
#include <optional>
#include <string>
#include <vector>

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

// How many bits a sent picture may have. The sender looks at the link 30 times a second; so do these.

namespace {
constexpr double kTick = 1.0 / 30;
constexpr uint32_t k6M = 6'000'000, k10M = 10'000'000;

// `seconds` in which the link always has something to carry, and carries `capacity` bits a second.
double Busy(BitRate& rate, double seconds, double capacity, double start = 0)
{
    double time = start, bytes = 0;
    for (; time < start + seconds; time += kTick, bytes += capacity / 8 * kTick) rate.Look(time, uint64_t(bytes), true);
    return time;
}
}

TEST(a_fast_link_is_left_alone)
{
    BitRate rate;
    CHECK_EQ(rate.Bits(k6M), k6M);
    for (int second = 0; second < 20; ++second) Busy(rate, 0.1, 40e6, second); // One large frame, once a second.
    CHECK_EQ(rate.Bits(k6M), k6M);
    CHECK_EQ(rate.Bits(k10M), k10M);
}

TEST(a_slow_link_gets_well_under_what_it_carries)
{
    BitRate rate;
    Busy(rate, 0.5, 3e6);
    CHECK(rate.Bits(k6M) >= 1'200'000 && rate.Bits(k6M) <= 2'400'000);
    Busy(rate, 5, 20'000, 1);
    CHECK(rate.Bits(k6M) >= 200'000); // Never below what still gives a picture.
}

TEST(a_standstill_says_nothing_about_the_speed)
{
    BitRate rate;
    for (int i = 0; i < 300; ++i) rate.Look(i * kTick, 5000, true);
    CHECK_EQ(rate.Bits(k6M), k6M);
}

TEST(a_link_that_keeps_up_gets_more_bit_by_bit)
{
    BitRate rate;
    const double start = Busy(rate, 0.5, 3e6);
    const uint32_t slow = rate.Bits(k6M);
    uint32_t last = slow;
    int steps = 0;
    for (int i = 0; i < 1800; ++i) {
        rate.Look(start + i * kTick, uint64_t(1'000'000 + i * 1000), false);
        const uint32_t now = rate.Bits(k6M);
        if (i == 60) CHECK_EQ(now, slow); // Not at once.
        if (now == last) continue;
        CHECK(now > last && now <= last * 1.3);
        last = now;
        ++steps;
    }
    CHECK_EQ(last, k6M);
    CHECK(steps > 3);
}

// From here on, the rules that the sender for Linux chooses.

// The link was full at 2 Mbit/s, kept up, and was empty for two seconds. Then it falls behind while it carries 8.
// Only that counts: what it carried before the empty time is from another moment, and would make it look slow.
TEST(a_full_link_of_before_an_empty_time_says_nothing)
{
    BitRate rate(BitRate::Rules::BackSoon);
    double time = 0, bytes = 0;
    for (; time < 0.9; time += kTick, bytes += 2e6 / 8 * kTick) rate.Look(time, uint64_t(bytes), false, true);
    for (; time < 2.9; time += kTick) rate.Look(time, uint64_t(bytes), false, false);
    for (; time < 3.3; time += kTick, bytes += 8e6 / 8 * kTick) rate.Look(time, uint64_t(bytes), true, true);
    CHECK(rate.Bits(k10M) >= 4'000'000 && rate.Bits(k10M) <= 5'200'000);
}

TEST(a_link_that_keeps_up_gets_more_soon_and_step_by_step)
{
    BitRate rate(BitRate::Rules::BackSoon);
    const double start = Busy(rate, 0.5, 3e6);
    const uint32_t slow = rate.Bits(k6M);
    uint32_t last = slow;
    int steps = 0;
    double full = 0;
    for (int i = 0; i < 1800; ++i) {
        rate.Look(start + i * kTick, uint64_t(1'000'000 + i * 1000), false);
        const uint32_t now = rate.Bits(k6M);
        if (i == 25) CHECK_EQ(now, slow); // Not at once.
        if (now == last) continue;
        CHECK(now > last && now <= last * 1.6);
        last = now;
        ++steps;
        if (now == k6M) full = i * kTick;
    }
    CHECK_EQ(last, k6M);
    CHECK(steps >= 3);
    CHECK(full < 4); // Soon enough that a picture is sharp again within 5 seconds.
}

// Each time it got more than the link carries, it falls behind again and starts from what the link carried.
TEST(a_link_that_stays_slow_keeps_its_picture_under_what_it_carries)
{
    BitRate rate(BitRate::Rules::BackSoon);
    double time = Busy(rate, 0.5, 3e6);
    uint64_t bytes = 1'000'000;
    for (int round = 0; round < 5; ++round) {
        for (; rate.Bits(k6M) < 3'000'000; time += kTick) rate.Look(time, bytes, false);
        time = Busy(rate, 0.5, 3e6, time);
        bytes += 1'000'000;
        CHECK(rate.Bits(k6M) <= 2'400'000);
    }
}

// Between the pictures that are skipped there are some that are not, while much still waits. The link is as full then.
TEST(a_link_that_is_full_but_skips_only_now_and_then_is_found_slow)
{
    BitRate rate(BitRate::Rules::BackSoon);
    double bytes = 0;
    for (int i = 0; i < 30; ++i, bytes += 3e6 / 8 * kTick) rate.Look(i * kTick, uint64_t(bytes), i % 4 == 0, true);
    CHECK(rate.Bits(k6M) >= 1'200'000 && rate.Bits(k6M) <= 2'400'000);
}

TEST(a_link_that_is_full_and_skips_nothing_is_left_alone)
{
    BitRate rate(BitRate::Rules::BackSoon);
    double bytes = 0;
    for (int i = 0; i < 300; ++i, bytes += 3e6 / 8 * kTick) rate.Look(i * kTick, uint64_t(bytes), false, true);
    CHECK_EQ(rate.Bits(k6M), k6M);
}

// One large frame every 5 seconds says nothing about the link, however often it comes.
TEST(a_large_frame_now_and_then_is_forgotten)
{
    BitRate rate(BitRate::Rules::BackSoon);
    double bytes = 0;
    for (int second = 0; second < 60; second += 5) {
        double time = second;
        for (int i = 0; i < 4; ++i, time += kTick, bytes += 3e6 / 8 * kTick) rate.Look(time, uint64_t(bytes), true);
        for (; time < second + 5; time += kTick) rate.Look(time, uint64_t(bytes), false);
    }
    CHECK_EQ(rate.Bits(k6M), k6M);
}

TEST(one_frame_may_be_what_the_link_carries_in_a_fifth_of_a_second)
{
    BitRate rate(BitRate::Rules::BackSoon);
    // Of 4 Mbit/s, as long as nothing is known: the link may have got slow since it last had much to carry.
    CHECK_EQ(rate.LargestFrame(), 100'000u);
    // It has just fallen behind, at 2 Mbit/s: that counts at once, before the bit rate follows.
    double bytes = 0;
    for (int i = 0; i < 4; ++i, bytes += 2e6 / 8 * kTick) rate.Look(i * kTick, uint64_t(bytes), true);
    CHECK_EQ(rate.Bits(k10M), k10M);
    CHECK(rate.LargestFrame() >= 45'000 && rate.LargestFrame() <= 55'000);
    Busy(rate, 0.5, 2e6, 1);
    CHECK(rate.Bits(k10M) <= 1'200'000);
    CHECK(rate.LargestFrame() >= 45'000 && rate.LargestFrame() <= 55'000);
}

// With few bits a second, one frame of the usual size is much already. That is no reason to stay coarse.
TEST(a_link_that_keeps_up_gets_more_also_while_much_waits_now_and_then)
{
    BitRate rate(BitRate::Rules::BackSoon);
    const double start = Busy(rate, 0.5, 3e6);
    double full = 0;
    for (int i = 0; i < 300 && !full; ++i) {
        rate.Look(start + i * kTick, uint64_t(1'000'000 + i * 5000), false, i % 10 < 2);
        if (rate.Bits(k6M) == k6M) full = i * kTick;
    }
    CHECK(full > 0 && full < 4);
}

TEST(much_waits_before_a_picture_is_skipped)
{
    BitRate rate(BitRate::Rules::BackSoon);
    for (const double roundTrip : { 0.0, 0.032, 0.2 }) {
        CHECK(rate.MuchWaits(roundTrip) < rate.MayWait(roundTrip));
        CHECK(rate.MuchWaits(roundTrip) >= uint64_t(10e6 / 8 * roundTrip)); // More than is on the wire anyway.
    }
}

TEST(a_frame_that_is_too_large_halves_the_bits)
{
    BitRate rate;
    rate.HalveFrom(k10M);
    CHECK_EQ(rate.Bits(k10M), 5'000'000u);
    CHECK_EQ(rate.Bits(k6M), 5'000'000u);
}

TEST(what_may_wait_grows_with_the_distance_and_shrinks_with_the_speed)
{
    BitRate rate;
    CHECK_EQ(rate.MayWait(0), 64u * 1024);
    CHECK(rate.MayWait(0.1) >= 64 * 1024 + 100'000);
    Busy(rate, 0.5, 2e6);
    CHECK(rate.MayWait(0) >= 8 * 1024 && rate.MayWait(0) <= 32 * 1024);
}

TEST(the_time_in_the_squares_is_read_back_and_a_wrong_square_is_seen)
{
    constexpr uint64_t time = 1'766'600'000'123;
    const uint64_t code = testing::SquaresOf(time);
    std::vector<uint8_t> y(size_t(k720.width) * k720.height, 128);
    const auto draw = [&](uint64_t squares) {
        for (uint32_t row = 0; row < 16; ++row)
            for (uint32_t x = 0; x < 48 * 16; ++x) y[size_t(row) * k720.width + x] = squares >> (47 - x / 16) & 1 ? 235 : 16;
    };
    draw(code);
    CHECK_EQ(testing::TimeShown(y.data(), k720.width), time);
    draw(code ^ 1ull << 20);
    CHECK_EQ(testing::TimeShown(y.data(), k720.width), 0u);
    std::fill(y.begin(), y.end(), uint8_t(128));
    CHECK_EQ(testing::TimeShown(y.data(), k720.width), 0u);
}

int main() { return check::RunAll(); }
