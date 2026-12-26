// The pictures of a PipeWire node, from a made-up screen. Needs a running PipeWire (linux/tests/session.sh).
#include "../../tests/check.h"
#include "busy_wait.h"
#include "made_up_screen.h"
#include "pw_stream.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

using namespace deskcam;
using namespace std::chrono_literals;

namespace {
template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    for (const auto end = std::chrono::steady_clock::now() + time; !done(); std::this_thread::sleep_for(2ms))
        if (std::chrono::steady_clock::now() > end) return false;
    return true;
}

// `colour` everywhere, and a window of another colour, opaque, with a shadow around it.
MadeUpScreen::Paint WindowOn(Size size, Rect window, uint8_t colour)
{
    return [=](uint8_t* bgra, uint32_t stride) {
        for (uint32_t y = 0; y < size.height; ++y)
            for (uint32_t x = 0; x < size.width; ++x) {
                const bool in = x >= window.x && x < window.x + window.width && y >= window.y
                    && y < window.y + window.height;
                uint8_t* p = bgra + y * stride + x * 4;
                p[0] = p[1] = p[2] = in ? colour : 7;
                p[3] = in ? 255 : 100;
            }
    };
}

MadeUpScreen::Paint All(Size size, uint8_t colour) { return WindowOn(size, { 0, 0, size.width, size.height }, colour); }

struct Watcher {
    explicit Watcher(PwStream::Target target)
    {
        std::string problem;
        stream = PwStream::Open(target, { [this] { ++firsts; }, [this] { ++ends; } }, problem);
        if (!stream) throw std::runtime_error(problem);
    }

    explicit Watcher(const MadeUpScreen& screen) : Watcher(PwStream::Target{ -1, screen.Node(), {} }) {}

    // Waits for a picture of this size that is this colour in every pixel.
    void Expect(Size size, uint8_t colour, int line) const
    {
        std::string got = "nothing";
        if (Within(kBusy, [&] {
                const auto image = stream->Newest();
                if (!image) return false;
                got = std::to_string(image->size.width) + "x" + std::to_string(image->size.height) + " of "
                    + std::to_string(image->bgra[0]);
                if (!(image->size == size)) return false;
                for (size_t i = 0; i < size_t(size.width) * size.height * 4; i += 4)
                    if (image->bgra[i] != colour || image->bgra[i + 2] != colour) return false;
                return true;
            }))
            return;
        check::Fail(__FILE__, line, "got " + got);
    }

    std::atomic<int> firsts = 0, ends = 0;
    std::unique_ptr<PwStream> stream; // Last: no event comes once it is gone.
};
}

TEST(a_window_comes_without_what_is_around_it)
{
    const Size size{ 320, 200 };
    MadeUpScreen screen(size);
    Watcher watcher(screen);
    CHECK(screen.Show(WindowOn(size, { 40, 30, 121, 77 }, 200), MadeUpScreen::Region{ 25, 20, 150, 100 }));
    watcher.Expect({ 121, 77 }, 200, __LINE__);
    CHECK_EQ(watcher.firsts.load(), 1);
    // It moves and grows, and the size of the whole stays.
    CHECK(screen.Show(WindowOn(size, { 5, 6, 200, 150 }, 90), MadeUpScreen::Region{ 0, 0, 210, 160 }));
    watcher.Expect({ 200, 150 }, 90, __LINE__);
    CHECK_EQ(watcher.firsts.load(), 1);
    CHECK_EQ(watcher.ends.load(), 0);
}

TEST(a_monitor_comes_whole)
{
    for (const bool seeThrough : { true, false }) {
        MadeUpScreen screen({ 320, 200 }, seeThrough);
        Watcher watcher(screen);
        CHECK(screen.Show(All({ 320, 200 }, 50)));
        watcher.Expect({ 320, 200 }, 50, __LINE__);
    }
}

TEST(without_a_fourth_byte_nothing_is_taken_for_a_shadow)
{
    const Size size{ 100, 80 };
    MadeUpScreen screen(size, false);
    Watcher watcher(screen);
    CHECK(screen.Show([&](uint8_t* bgra, uint32_t stride) {
        std::memset(bgra, 60, size_t(stride) * size.height);
        for (uint32_t y = 20; y < 60; ++y)
            for (uint32_t x = 20; x < 60; ++x) bgra[y * stride + x * 4 + 3] = 255;
    }));
    watcher.Expect(size, 60, __LINE__);
}

TEST(a_place_that_is_partly_outside_is_no_harm)
{
    const Size size{ 100, 80 };
    MadeUpScreen screen(size);
    Watcher watcher(screen);
    CHECK(screen.Show(All(size, 10), MadeUpScreen::Region{ -20, -10, 60, 50 }));
    watcher.Expect({ 40, 40 }, 10, __LINE__);
    CHECK(screen.Show(All(size, 20), MadeUpScreen::Region{ 70, 60, 0xFFFFFFFF, 0xFFFFFFFF }));
    watcher.Expect({ 30, 20 }, 20, __LINE__);
    CHECK(screen.Show(All(size, 30), MadeUpScreen::Region{ 500, 500, 10, 10 }));
    watcher.Expect(size, 30, __LINE__);
}

TEST(a_buffer_that_says_too_much_or_nothing_is_left_out)
{
    const Size size{ 100, 80 };
    MadeUpScreen screen(size);
    Watcher watcher(screen);
    CHECK(screen.Show(All(size, 10)));
    watcher.Expect(size, 10, __LINE__);
    CHECK(screen.ShowBroken(0, 464));
    CHECK(screen.ShowBroken(464 * 80, 1 << 20));
    CHECK(screen.ShowBroken(464 * 80, 8));
    CHECK(screen.ShowBroken(464 * 80, -464));
    std::this_thread::sleep_for(100ms);
    watcher.Expect(size, 10, __LINE__);
    CHECK(screen.Show(All(size, 11)));
    watcher.Expect(size, 11, __LINE__);
}

TEST(the_size_can_change_at_any_time)
{
    MadeUpScreen screen({ 320, 200 });
    Watcher watcher(screen);
    uint8_t colour = 20;
    for (const Size size : { Size{ 320, 200 }, { 640, 480 }, { 33, 17 }, { 1920, 1080 }, { 1920, 1080 } }) {
        screen.Resize(size);
        CHECK(screen.Show(All(size, ++colour)));
        watcher.Expect(size, colour, __LINE__);
    }
    CHECK_EQ(watcher.firsts.load(), 1);
    CHECK_EQ(watcher.ends.load(), 0);
}

// GNOME draws a window that was resized in its old size once more, says the new size beside it, and then nothing.
TEST(after_a_new_size_it_asks_once_more)
{
    const Size size{ 320, 200 };
    MadeUpScreen screen(size);
    Watcher watcher(screen);
    const MadeUpScreen::Region small{ 0, 0, 100, 80 }, large{ 0, 0, 200, 150 };
    CHECK(screen.Show(All(size, 10), small));
    CHECK(screen.Show(All(size, 11), small));
    watcher.Expect({ 100, 80 }, 11, __LINE__);
    std::this_thread::sleep_for(400ms);
    CHECK_EQ(screen.Starts(), 1); // Nothing changed, so there is nothing to ask.

    for (uint32_t i = 1; i <= 10; ++i) { // Not while it still changes.
        CHECK(screen.Show(All(size, 12), MadeUpScreen::Region{ 0, 0, 100 + i, 80 }));
        std::this_thread::sleep_for(20ms);
    }
    CHECK(screen.Show(All(size, 13), large));
    CHECK_EQ(screen.Starts(), 1);
    CHECK(Within(kBusy, [&] { return screen.Starts() == 2; }));
    watcher.Expect({ 200, 150 }, 13, __LINE__); // Until the answer comes, the picture stays.
    CHECK(screen.Show(All(size, 14), large));
    watcher.Expect({ 200, 150 }, 14, __LINE__);
    std::this_thread::sleep_for(400ms);
    CHECK_EQ(screen.Starts(), 2);

    // While nobody needs it, asking would switch it on.
    CHECK(screen.Show(All(size, 15), small));
    watcher.Expect({ 100, 80 }, 15, __LINE__);
    watcher.stream->SetActive(false);
    std::this_thread::sleep_for(400ms);
    CHECK(!screen.Watched());
    CHECK_EQ(screen.Starts(), 2);
}

TEST(a_still_window_keeps_its_picture)
{
    MadeUpScreen screen({ 64, 64 });
    Watcher watcher(screen);
    CHECK(screen.Show(All({ 64, 64 }, 33)));
    watcher.Expect({ 64, 64 }, 33, __LINE__);
    std::this_thread::sleep_for(500ms);
    watcher.Expect({ 64, 64 }, 33, __LINE__);
    CHECK_EQ(watcher.ends.load(), 0);
}

TEST(a_picture_that_somebody_holds_does_not_change)
{
    MadeUpScreen screen({ 64, 64 });
    Watcher watcher(screen);
    CHECK(screen.Show(All({ 64, 64 }, 1)));
    watcher.Expect({ 64, 64 }, 1, __LINE__);
    const auto held = watcher.stream->Newest();
    for (uint8_t colour = 2; colour < 8; ++colour) {
        CHECK(screen.Show(All({ 64, 64 }, colour)));
        watcher.Expect({ 64, 64 }, colour, __LINE__);
    }
    CHECK_EQ(int(held->bgra[0]), 1);
}

TEST(while_nobody_needs_it_no_picture_is_made)
{
    MadeUpScreen screen({ 64, 64 });
    Watcher watcher(screen);
    CHECK(screen.Show(All({ 64, 64 }, 33)));
    watcher.Expect({ 64, 64 }, 33, __LINE__);
    watcher.stream->SetActive(false);
    CHECK(Within(kBusy, [&] { return !screen.Watched(); }));
    watcher.Expect({ 64, 64 }, 33, __LINE__); // The last one stays.
    watcher.stream->SetActive(true);
    CHECK(Within(kBusy, [&] { return screen.Watched(); }));
    CHECK(screen.Show(All({ 64, 64 }, 44)));
    watcher.Expect({ 64, 64 }, 44, __LINE__);
    CHECK_EQ(watcher.ends.load(), 0);
}

TEST(when_the_window_is_closed_the_picture_goes)
{
    for (const bool active : { true, false }) {
        MadeUpScreen other({ 64, 64 }); // Another one is there, and is not taken in its place.
        auto screen = std::make_unique<MadeUpScreen>(Size{ 64, 64 });
        Watcher watcher(*screen);
        CHECK(screen->Show(All({ 64, 64 }, 33)));
        watcher.Expect({ 64, 64 }, 33, __LINE__);
        watcher.stream->SetActive(active);
        CHECK(Within(kBusy, [&] { return screen->Watched() == active; }));
        screen.reset();
        CHECK(Within(kBusy, [&] { return watcher.ends == 1; }));
        CHECK(!watcher.stream->Newest());
        std::this_thread::sleep_for(300ms);
        CHECK(!other.Watched());
        CHECK_EQ(watcher.ends.load(), 1);
        watcher.stream->SetActive(true); // No harm.
    }
}

TEST(the_serial_number_finds_the_same_node)
{
    MadeUpScreen other({ 32, 32 }), screen({ 64, 64 });
    Watcher watcher(PwStream::Target{ -1, other.Node(), screen.Serial() });
    CHECK(screen.Show(All({ 64, 64 }, 33)));
    watcher.Expect({ 64, 64 }, 33, __LINE__);
    CHECK(!other.Watched());
}

TEST(a_node_that_is_not_there_ends_at_once)
{
    Watcher watcher(PwStream::Target{ -1, 0, uint64_t(4000000) });
    CHECK(Within(kBusy, [&] { return watcher.ends == 1; }));
    CHECK_EQ(watcher.firsts.load(), 0);
}

TEST(a_connection_that_is_none_is_a_problem_and_not_a_crash)
{
    int ends[2];
    CHECK(!pipe(ends));
    close(ends[0]);
    std::atomic<int> over = 0;
    std::string problem;
    const auto stream = PwStream::Open({ ends[1], 5, {} }, { {}, [&] { ++over; } }, problem);
    if (stream)
        CHECK(Within(kBusy, [&] { return over == 1; }));
    else
        CHECK(!problem.empty());
}

int main(int argc, char** argv) { return check::RunAll(argc > 1 ? argv[1] : ""); }
