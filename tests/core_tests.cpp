#include "check.h"
#include "core/bit_rate.h"
#include "core/about.h"
#include "core/crop.h"
#include "core/frame_channel.h"
#include "core/geometry.h"
#include "core/title_strip.h"
#include "time_squares.h"

#include <atomic>
#include <fstream>
#include <thread>
#include <vector>

using namespace deskcam;

namespace {
constexpr Size k720{ 1280, 720 };
constexpr Size k1080{ 1920, 1080 };

std::vector<uint8_t> Solid(Size s, uint8_t v) { return std::vector<uint8_t>(Nv12Bytes(s), v); }

std::wstring UniqueSid()
{
    // A well-formed SID that no one has, so tests never meet a running DeskCam.
    static int n = 0;
    return L"S-1-5-21-1-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++n) + L"-1001";
}

void Publish(FrameWriter& w, Size s, uint8_t v)
{
    auto frame = Solid(s, v);
    w.Publish(s, frame.data(), s.width, frame.data() + s.width * s.height, s.width);
}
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

// A window that answers HTCAPTION in the top `height` pixels, outside its tabs.
HitTest Strip(uint32_t height, uint32_t tabsEnd = 0)
{
    return [=](uint32_t x, uint32_t y) -> std::optional<intptr_t> { return x >= tabsEnd && y < height ? HTCAPTION : HTCLIENT; };
}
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

TEST(title_strip_is_as_high_as_the_window_says)
{
    for (uint32_t h : { 30, 33, 35, 41, 42 }) CHECK(TitleStripHeight({ 1600, 900 }, 96, Strip(h)) == h);
    for (uint32_t h : { 60, 63, 82, 84 }) CHECK(TitleStripHeight({ 1600, 900 }, 192, Strip(h)) == h);
}

TEST(title_strip_is_found_beside_a_full_row_of_tabs)
{
    CHECK(TitleStripHeight({ 1600, 900 }, 96, Strip(41, 1600 - 170)) == 41u);
}

TEST(title_strip_below_a_resize_edge_is_found)
{
    const auto hit = [](uint32_t, uint32_t y) -> std::optional<intptr_t> { return y < 9 ? HTTOP : y < 42 ? HTCAPTION : HTCLIENT; };
    CHECK(TitleStripHeight({ 1600, 900 }, 96, hit) == 42u);
}

TEST(no_title_strip_without_a_believable_answer)
{
    CHECK(!TitleStripHeight({ 1600, 900 }, 96, Strip(0)));
    CHECK(!TitleStripHeight({ 1600, 900 }, 96, Strip(900))); // Dragged by its whole content.
    CHECK(!TitleStripHeight({ 1600, 900 }, 96, [](uint32_t, uint32_t) { return std::optional<intptr_t>(); }));
    CHECK(!TitleStripHeight({ 0, 0 }, 96, Strip(30)));
    CHECK(!TitleStripHeight({ 1600, 20 }, 96, Strip(30)));
}

// Frame channel

TEST(writer_cannot_open_before_a_reader_exists)
{
    CHECK(!FrameWriter::Open(UniqueSid()));
}

TEST(reader_refuses_a_bad_sid_or_size)
{
    CHECK(!FrameReader::Create(L"..\\evil", k720));
    CHECK(!FrameReader::Create(UniqueSid(), { 1281, 720 }));
    CHECK(!FrameReader::Create(UniqueSid(), { 100000, 100000 }));
}

TEST(writer_sees_the_size_the_reader_wants)
{
    auto sid = UniqueSid();
    auto reader = FrameReader::Create(sid, k1080);
    CHECK(reader);
    auto writer = FrameWriter::Open(sid);
    CHECK(writer);
    CHECK(writer->Wanted() == k1080);
}

TEST(no_frame_before_the_first_publish)
{
    auto sid = UniqueSid();
    auto reader = FrameReader::Create(sid, k720);
    auto writer = FrameWriter::Open(sid);
    auto buf = Solid(k720, 7);
    CHECK(!reader->Read(buf.data()));
}

TEST(published_frame_arrives_and_repeats)
{
    auto sid = UniqueSid();
    auto reader = FrameReader::Create(sid, k720);
    auto writer = FrameWriter::Open(sid);
    auto buf = Solid(k720, 0);
    for (uint8_t v = 1; v < 10; ++v) {
        Publish(*writer, k720, v);
        CHECK(reader->Read(buf.data()));
        CHECK(buf == Solid(k720, v));
        CHECK(reader->Read(buf.data()));
        CHECK(buf == Solid(k720, v));
    }
}

TEST(publish_removes_row_padding)
{
    auto sid = UniqueSid();
    auto reader = FrameReader::Create(sid, k720);
    auto writer = FrameWriter::Open(sid);
    const uint32_t pitch = 1536;
    std::vector<uint8_t> padded(pitch * 1080, 0xEE);
    for (uint32_t y = 0; y < 1080; ++y) memset(padded.data() + y * pitch, y < 720 ? 0x22 : 0x33, 1280);
    writer->Publish(k720, padded.data(), pitch, padded.data() + 720 * pitch, pitch);
    auto buf = Solid(k720, 0);
    CHECK(reader->Read(buf.data()));
    CHECK_EQ(int(buf[0]), 0x22);
    CHECK_EQ(int(buf[1280 * 720 - 1]), 0x22);
    CHECK_EQ(int(buf[1280 * 720]), 0x33);
    CHECK_EQ(int(buf.back()), 0x33);
}

TEST(frame_of_another_size_is_not_read)
{
    auto sid = UniqueSid();
    auto reader = FrameReader::Create(sid, k720);
    auto writer = FrameWriter::Open(sid);
    Publish(*writer, k1080, 5);
    auto buf = Solid(k720, 0);
    CHECK(!reader->Read(buf.data()));
}

TEST(reader_goes_blank_when_the_app_stops_beating)
{
    auto sid = UniqueSid();
    auto reader = FrameReader::Create(sid, k720);
    auto writer = FrameWriter::Open(sid);
    Publish(*writer, k720, 5);
    auto buf = Solid(k720, 0);
    const auto now = GetTickCount64();
    CHECK(reader->Read(buf.data(), now));
    CHECK(!reader->Read(buf.data(), now + kStaleMs + 100));
    writer->Beat(now + kStaleMs + 100);
    CHECK(reader->Read(buf.data(), now + kStaleMs + 200));
}

TEST(writer_knows_when_the_reader_is_gone)
{
    auto sid = UniqueSid();
    auto reader = FrameReader::Create(sid, k720);
    auto writer = FrameWriter::Open(sid);
    const auto now = GetTickCount64();
    CHECK(writer->ReaderAlive(now));
    CHECK(!writer->ReaderAlive(now + kStaleMs + 100));
    auto buf = Solid(k720, 0);
    reader->Read(buf.data(), now + kStaleMs + 100);
    CHECK(writer->ReaderAlive(now + kStaleMs + 200));
}

TEST(new_reader_never_sees_an_old_picture_and_asks_for_a_new_one)
{
    // The writer holds the memory open, so a frame from the last call is still in it.
    auto sid = UniqueSid();
    auto first = FrameReader::Create(sid, k720);
    auto writer = FrameWriter::Open(sid);
    CHECK(writer->TakeRefresh());
    CHECK(!writer->TakeRefresh());
    Publish(*writer, k720, 5);
    first.reset();

    auto second = FrameReader::Create(sid, k720);
    CHECK(second);
    auto buf = Solid(k720, 0);
    CHECK(!second->Read(buf.data()));
    CHECK(writer->TakeRefresh());
    Publish(*writer, k720, 6);
    CHECK(second->Read(buf.data()));
    CHECK(buf == Solid(k720, 6));
}

TEST(frames_are_never_torn)
{
    auto sid = UniqueSid();
    auto reader = FrameReader::Create(sid, k720);
    auto writer = FrameWriter::Open(sid);
    std::atomic<bool> stop = false;
    std::thread producer([&] {
        std::vector<std::vector<uint8_t>> frames;
        for (int v = 0; v < 8; ++v) frames.push_back(Solid(k720, uint8_t(v + 1)));
        for (size_t i = 0; !stop; ++i) {
            auto& f = frames[i % frames.size()];
            writer->Publish(k720, f.data(), 1280, f.data() + 1280 * 720, 1280);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    auto buf = Solid(k720, 0);
    int good = 0, torn = 0;
    const auto deadline = GetTickCount64() + 20000;
    while (good < 1000 && GetTickCount64() < deadline) {
        if (!reader->Read(buf.data())) continue;
        ++good;
        for (auto b : buf) if (b != buf[0]) { ++torn; break; }
    }
    stop = true;
    producer.join();
    CHECK_EQ(torn, 0);
    CHECK_EQ(good, 1000);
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
