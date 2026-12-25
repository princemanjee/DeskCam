// The part of core_tests for what src/core has on Windows only.
#include "check.h"
#include "core/frame_channel.h"
#include "core/title_strip.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace deskcam;

namespace {
constexpr Size k720{ 1280, 720 };
constexpr Size k1080{ 1920, 1080 };

// A window that answers HTCAPTION in the top `height` pixels, outside its tabs.
HitTest Strip(uint32_t height, uint32_t tabsEnd = 0)
{
    return [=](uint32_t x, uint32_t y) -> std::optional<intptr_t> { return x >= tabsEnd && y < height ? HTCAPTION : HTCLIENT; };
}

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

// The title bar that a window draws itself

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
