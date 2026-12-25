// What src/core has on every system. The part for Windows is in core_windows_tests.cpp.
#include "check.h"
#include "core/bit_rate.h"
#include "core/coarseness.h"
#include "core/about.h"
#include "core/crop.h"
#include "core/geometry.h"
#include "time_squares.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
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

// From here on, the rules that the senders for Linux and Windows choose.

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

// How coarse each picture is. The same tests as CoarsenessTests.swift on the Mac.

namespace {
// An encoder that is made up, with the numbers of the real ones at 1920x1080: a picture in which everything is new
// costs 1 MB at step 13 and a tenth less with each step, and a picture that is finer than the one before costs a
// tenth of a whole one for each step, beside what moves.
struct MadeUpSender {
    static constexpr uint64_t kEach = 33'333;
    explicit MadeUpSender(uint32_t bitRate, double finer = 0.1, int finestStill = Coarseness::kFinest)
        : how(bitRate, false, finestStill), finer_(finer) {}

    static size_t Whole(int step) { return size_t(1'000'000 * std::pow(0.9, step - 13)); }

    // Frames of a picture of which this share moves. Returns the sizes.
    std::vector<size_t> Send(int frames, double moving = 0.02, size_t most = 100'000, bool same = false)
    {
        std::vector<size_t> sizes;
        for (int i = 0; i < frames; ++i) {
            time += kEach;
            how.Next(time, most, false, same);
            const int before = before_.value_or(how.Step());
            size_t size = size_t(double(Whole(how.Step())) * std::min(1.0, moving + finer_ * std::max(0, before - how.Step())));
            bool isKey = false;
            for (int tries = 0; how.Again(size, isKey, most, tries); ++tries) {
                size = Whole(how.Step());
                isKey = true;
                ++madeAgain;
            }
            before_ = how.Step();
            how.Made(size, isKey);
            sizes.push_back(size);
        }
        return sizes;
    }

    Coarseness how;
    uint64_t time = 1000;
    int madeAgain = 0;

private:
    std::optional<int> before_;
    const double finer_; // Of a whole picture, for each step that a picture is finer than the one before.
};

size_t Sum(const std::vector<size_t>& sizes)
{
    size_t sum = 0;
    for (const size_t s : sizes) sum += s;
    return sum;
}
}

TEST(a_picture_that_moves_keeps_to_the_bit_rate)
{
    for (const uint32_t bits : { 1'500'000u, 6'000'000u }) {
        MadeUpSender s(bits);
        s.Send(150);
        const double rate = double(Sum(s.Send(150))) * 8 / 5;
        CHECK(rate >= bits * 0.5 && rate <= bits * 1.15);
    }
}

// Each step to a finer picture is a frame too, and none of them is so large that it has to be made again, coarse.
TEST(a_picture_that_stands_still_gets_fine_step_by_step)
{
    MadeUpSender s(6'000'000);
    const auto sizes = s.Send(90, 0.0001);
    CHECK(s.how.Step() <= 20);
    CHECK_EQ(s.madeAgain, 0);
    CHECK(*std::max_element(sizes.begin(), sizes.end()) <= 150'000);
    // And as fine as it gets where that costs little, as on a page of text.
    MadeUpSender page(6'000'000, 0.02);
    page.Send(90, 0.0001);
    CHECK(page.how.IsAsFineAsItGets());
}

// The step that it says is for the next picture. While that one is finer than the last and not made yet, sending the
// picture once more does gain something: a sender that stopped there would leave the last step out.
TEST(a_picture_that_stands_still_is_not_as_fine_as_it_gets_before_its_finest_frame_is_made)
{
    MadeUpSender page(6'000'000, 0.02);
    page.Send(1, 1);
    int finest = Coarseness::kCoarsest, madeAt = Coarseness::kCoarsest;
    for (int i = 0; i < 300 && !page.how.IsAsFineAsItGets(); ++i) {
        madeAt = page.how.Step();
        page.Send(1, 0.0001);
        finest = std::min(finest, page.how.Step());
    }
    CHECK(page.how.IsAsFineAsItGets());
    CHECK_EQ(finest, Coarseness::kFinest);
    CHECK_EQ(madeAt, Coarseness::kFinest);
}

// The encoders of Windows leave a pixel of small text 0.8 of 255 from what was drawn at step 13. A picture that
// is the same once more may get finer than that, where the sender says so, one step at a time; one that moves may
// not, however little, and is back at 13 at once.
TEST(a_picture_that_is_the_same_once_more_may_get_finer_than_one_that_moves)
{
    MadeUpSender page(10'000'000, 0.01, 8);
    page.Send(1, 1);
    const int first = page.madeAgain;
    std::vector<int> steps;
    std::vector<size_t> sizes;
    for (int i = 0; i < 150; ++i) {
        sizes.push_back(page.Send(1, 0.0001, 100'000, true)[0]);
        steps.push_back(page.how.Step());
    }
    CHECK(page.how.IsAsFineAsItGets());
    CHECK_EQ(page.how.Step(), 8);
    CHECK_EQ(page.madeAgain, first); // None was made again, coarse.
    CHECK(*std::max_element(sizes.begin(), sizes.end()) <= 150'000);
    for (size_t i = 1; i < steps.size(); ++i) {
        CHECK(steps[i] <= steps[i - 1]);
        if (steps[i] < Coarseness::kFinest) CHECK(steps[i - 1] - steps[i] <= 1);
    }
    page.Send(1, 0.02);
    CHECK_EQ(page.how.Step(), Coarseness::kFinest);
    // And one in which next to nothing moves does not get there.
    MadeUpSender moving(40'000'000, 0.01, 8);
    moving.Send(300, 0.0001);
    CHECK_EQ(moving.how.Step(), Coarseness::kFinest);
}

// On a slow link a frame may be small, and each step to a finer picture is a frame. The picture gets as fine as such
// frames allow and stays so: it is not coarse again later, and it says when sending it again gains nothing.
TEST(on_a_slow_link_a_picture_that_stands_still_gets_as_fine_as_the_link_allows_and_stays_so)
{
    MadeUpSender s(1'300'000);
    s.Send(1, 1, 50'000);
    const int first = s.madeAgain;
    std::vector<int> steps;
    std::vector<bool> fine;
    for (int i = 0; i < 600; ++i) {
        s.Send(1, 0.00001, 50'000);
        steps.push_back(s.how.Step());
        fine.push_back(s.how.IsAsFineAsItGets());
    }
    CHECK_EQ(s.madeAgain, first); // None was made again, coarse.
    for (size_t i = 1; i < steps.size(); ++i) CHECK(steps[i] <= steps[i - 1]);
    // A step finer than 16 would be a frame of more than 75 KB, which is half as much again as a frame may be.
    CHECK(steps.back() <= 17);
    const auto at = std::find(fine.begin(), fine.end(), true);
    CHECK(at - fine.begin() < 300);
    CHECK(std::find(at, fine.end(), false) == fine.end());
}

TEST(one_large_frame_changes_nothing)
{
    MadeUpSender s(6'000'000);
    s.Send(150);
    const int before = s.how.Step();
    s.Send(1, 0.2, SIZE_MAX);
    CHECK(s.how.Step() <= before + 2);
    s.Send(15);
    CHECK(std::abs(s.how.Step() - before) <= 2);
}

// The frame is made again as a key frame, coarser by as much as it was too large, and a little more.
TEST(a_frame_that_is_too_large_is_made_again_so_that_it_is_not)
{
    MadeUpSender s(10'000'000);
    s.Send(150);
    CHECK(MadeUpSender::Whole(s.how.Step()) > 200'000); // The test needs a picture that is too large at first.
    const size_t size = s.Send(1, 1)[0];
    CHECK(size >= 50'000 && size <= 100'000);
}

// When the link has just fallen behind, little may go. As a key frame the picture would be larger, not smaller.
TEST(a_frame_of_the_usual_size_is_not_made_again)
{
    MadeUpSender s(6'000'000);
    s.Send(1, 1); // A key frame would be about this large.
    s.Send(150);
    const size_t usual = s.Send(1)[0];
    const size_t size = s.Send(1, 0.02, usual / 2)[0];
    CHECK_EQ(s.madeAgain, 1); // Only the first of all was made again.
    CHECK(size > usual / 2 && size < usual * 2);
}

TEST(a_frame_is_not_made_again_for_ever)
{
    Coarseness how(10'000'000);
    how.Next(1000, 16'000);
    int tries = 0;
    while (how.Again(400'000, tries > 0, 16'000, tries)) ++tries;
    CHECK(tries <= 3 && how.Step() <= Coarseness::kCoarsest);
}

// So much has moved by then that the frame costs nearly what a whole new picture does. What one costs is known from
// the last time when everything was new.
TEST(after_pictures_that_were_skipped_the_next_one_is_coarse_enough_for_its_frame)
{
    MadeUpSender s(6'000'000);
    s.Send(150);
    s.Send(1, 1);
    s.Send(30);
    CHECK(MadeUpSender::Whole(s.how.Step()) > 100'000); // The test needs a picture that would be too large.
    s.how.Next(s.time + 11 * MadeUpSender::kEach, 100'000);
    CHECK(MadeUpSender::Whole(s.how.Step()) <= 100'000);
}

TEST(with_fewer_bits_it_gets_coarser_and_with_more_finer_again)
{
    MadeUpSender s(6'000'000);
    s.Send(150);
    const int fine = s.how.Step();
    s.how.SetBitRate(1'500'000);
    s.Send(60);
    CHECK(s.how.Step() >= fine + 8);
    s.how.SetBitRate(6'000'000);
    s.Send(90);
    CHECK(s.how.Step() <= fine + 2);
}

// Some encoders find a picture again that has moved while pictures were skipped, and their next frame is small. The
// one of Windows does not: its frame then costs what a whole new picture does, which makes the next pictures wait, so
// skipping feeds itself. The sender has to know which kind it has.
TEST(it_is_seen_when_a_frame_after_skipped_pictures_costs_a_whole_picture)
{
    Coarseness how(2'400'000);
    uint64_t time = 1000;
    const auto send = [&](int skipped, double share) {
        time += MadeUpSender::kEach * uint64_t(skipped + 1);
        how.Next(time, 100'000);
        how.Made(size_t(double(MadeUpSender::Whole(how.Step())) * share), false);
    };
    how.Next(time, SIZE_MAX);
    how.Made(MadeUpSender::Whole(how.Step()), true); // What a whole picture costs is known from a key frame.
    CHECK(!how.SkippingGainsNothing());
    for (int i = 0; i < 30; ++i) send(0, 0.03);
    send(5, 0.05); // Found again.
    CHECK(!how.SkippingGainsNothing());
    send(5, 0.95);
    CHECK(how.SkippingGainsNothing());
    for (int i = 0; i < 30; ++i) send(0, 0.03);
    send(1, 0.03); // One picture is too few to say.
    CHECK(how.SkippingGainsNothing());
    send(5, 0.05);
    CHECK(!how.SkippingGainsNothing());
}

// For an encoder like that: a picture that is not skipped while too much waits costs as little as it can.
TEST(a_picture_is_as_coarse_as_it_gets_when_it_is_told_so_and_finer_again_afterwards)
{
    MadeUpSender s(6'000'000);
    s.Send(150);
    const int fine = s.how.Step();
    CHECK(fine < Coarseness::kCoarsest - 8);
    s.time += MadeUpSender::kEach;
    s.how.Next(s.time, 100'000, true);
    CHECK_EQ(s.how.Step(), Coarseness::kCoarsest);
    s.how.Made(2'000, false);
    s.Send(150);
    CHECK(s.how.Step() <= fine + 2);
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
