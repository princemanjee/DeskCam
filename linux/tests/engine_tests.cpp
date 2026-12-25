// Who needs the picture, and what the camera and the window then show. The camera is made up; with the real one:
// desktop_tests.cpp.
#include "../../tests/check.h"
#include "busy_wait.h"
#include "engine.h"
#include "made_up_camera.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>

using namespace deskcam;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };
constexpr int kBlack = 16, kWhite = 235;

template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    for (const auto end = Clock::now() + time; !done(); std::this_thread::sleep_for(1ms))
        if (Clock::now() > end) return false;
    return true;
}

struct Setup {
    // One picture, all white.
    void ShowWhite()
    {
        auto image = std::make_shared<Image>();
        image->size = { 64, 36 };
        image->bgra = std::make_unique<uint8_t[]>(64 * 36 * 4);
        std::memset(image->bgra.get(), 255, 64 * 36 * 4);
        const std::lock_guard hold(lock);
        shown = image;
    }
    void ShowNothing()
    {
        const std::lock_guard hold(lock);
        shown = nullptr;
    }
    void Start()
    {
        engine.StartCamera();
        CHECK(Within(kBusy, [&] { return camera.Open(); }));
    }

    MadeUpCamera camera;
    std::mutex lock;
    std::shared_ptr<const Image> shown;
    std::atomic<int> asked = 0, told = 0;
    Engine engine{ camera.Opener(),
                   [this] {
                       ++asked;
                       const std::lock_guard hold(lock);
                       return shown;
                   },
                   k720, [this] { ++told; } };
};

std::shared_ptr<const Finished> Received(Size size, uint8_t brightness)
{
    auto picture = std::make_shared<Finished>(Finished{ BlackI420(size), size });
    std::memset(picture->i420.data(), brightness, size_t(size.width) * size.height);
    return picture;
}
}

TEST(an_app_gets_30_pictures_a_second_of_the_source)
{
    Setup s;
    s.ShowWhite();
    s.Start();
    s.camera.SetRead(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kWhite; }));
    CHECK(check::OneOfThree([&] {
        const int before = s.camera.Written();
        std::this_thread::sleep_for(2s);
        const int written = s.camera.Written() - before; // Also while the source is still.
        std::printf("      %d pictures in 2 s\n", written);
        return written >= 57 && written <= 62;
    }));
}

TEST(without_a_source_the_picture_is_black)
{
    Setup s;
    s.ShowWhite();
    s.Start();
    s.camera.SetRead(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kWhite; }));
    s.ShowNothing();
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kBlack; }));
}

TEST(the_source_is_asked_only_while_somebody_looks)
{
    Setup s;
    s.ShowWhite();
    s.Start();
    const auto quiet = [&] {
        CHECK(Within(kBusy, [&] { return !s.engine.Now().needed; }));
        const int asked = s.asked, written = s.camera.Written();
        std::this_thread::sleep_for(300ms);
        CHECK_EQ(s.asked.load(), asked);
        CHECK_EQ(s.camera.Written(), written);
        CHECK(!s.engine.Preview());
    };
    quiet();

    s.camera.SetRead(true);
    CHECK(Within(kBusy, [&] { return s.engine.Now().needed; }));
    CHECK(s.engine.Now().read);
    CHECK(Within(kBusy, [&] { return s.camera.Written() > 3; }));
    s.camera.SetRead(false);
    quiet();
    CHECK(!s.engine.Now().read);

    s.engine.SetWindowShown(true);
    CHECK(Within(kBusy, [&] { return s.engine.Now().needed && s.asked > 3; }));
    CHECK(!s.engine.Now().read);
    s.engine.SetWindowShown(false);
    quiet();
    CHECK(s.told > 0);
}

TEST(the_window_shows_what_the_camera_shows)
{
    Setup s;
    s.ShowWhite();
    s.engine.SetWindowShown(true); // There is no camera yet, and the window has the picture all the same.
    CHECK(Within(kBusy, [&] { return s.engine.Preview() != nullptr; }));
    const auto first = s.engine.Preview();
    CHECK(first->size == k720);
    CHECK_EQ(first->i420.size(), size_t(1280 * 720 * 3 / 2));
    CHECK_EQ(int(first->i420[0]), kWhite);
    std::this_thread::sleep_for(200ms);
    CHECK(s.engine.Preview() == first); // The window need not draw a still source again.
    s.ShowNothing();
    CHECK(Within(kBusy, [&] { return s.engine.Preview()->i420[0] == kBlack; }));
}

TEST(stop_takes_the_camera_away_and_start_brings_it_back_with_the_same_source)
{
    Setup s;
    s.ShowWhite();
    s.Start();
    CHECK(s.engine.Now().camera);
    s.camera.SetRead(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kWhite; }));
    s.engine.StopCamera();
    CHECK(!s.engine.Now().camera); // The menu has its other word at once.
    CHECK(Within(kBusy, [&] { return !s.camera.Open(); }));
    CHECK_EQ(s.camera.Middle(), kBlack);
    CHECK(Within(kBusy, [&] { return !s.engine.Now().read; }));
    CHECK_EQ(s.engine.Now().problem, std::string());
    s.Start();
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kWhite; }));
}

TEST(a_new_size_comes_at_once_while_no_app_reads)
{
    Setup s;
    s.Start();
    CHECK(s.camera.Now() == k720);
    s.engine.SetSize(k1080);
    CHECK(Within(kBusy, [&] { return s.camera.Now() == k1080; }));
    CHECK(!s.engine.Now().waits);
    CHECK_EQ(s.camera.Opened(), 1);
}

TEST(a_new_size_waits_for_the_app_that_reads)
{
    Setup s;
    s.ShowWhite();
    s.Start();
    s.camera.SetRead(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kWhite; }));
    s.engine.SetWindowShown(true);
    s.engine.SetSize(k1080);
    CHECK(Within(kBusy, [&] { return s.engine.Now().waits; }));
    const int before = s.camera.Written();
    CHECK(Within(kBusy, [&] { return s.camera.Written() > before + 5; })); // The app goes on in the old size.
    CHECK(s.camera.Now() == k720);
    CHECK(s.engine.Preview()->size == k720);

    s.camera.SetRead(false);
    CHECK(Within(kBusy, [&] { return s.camera.Now() == k1080 && !s.engine.Now().waits; }));
    CHECK(Within(kBusy, [&] { return s.engine.Preview()->size == k1080; }));
}

TEST(after_a_crash_the_app_that_still_reads_keeps_its_size)
{
    Setup s;
    {
        Engine before(s.camera.Opener(), [] { return nullptr; }, k720, [] {});
        before.StartCamera();
        CHECK(Within(kBusy, [&] { return s.camera.Open(); }));
        s.camera.SetRead(true);
    }
    s.engine.SetSize(k1080);
    s.Start();
    CHECK(Within(kBusy, [&] { return s.engine.Now().waits; }));
    CHECK(s.camera.Now() == k720);
    s.camera.SetRead(false);
    CHECK(Within(kBusy, [&] { return s.camera.Now() == k1080 && !s.engine.Now().waits; }));
}

TEST(without_the_camera_the_user_is_told_why_and_the_window_goes_on)
{
    Setup s;
    s.camera.SetInstalled(false);
    s.ShowWhite();
    s.engine.StartCamera();
    CHECK(Within(kBusy, [&] { return !s.engine.Now().problem.empty(); }));
    CHECK_EQ(s.engine.Now().problem, std::string("The camera is not installed. Run this, then restart."));
    CHECK(!s.engine.Now().camera);
    s.engine.SetWindowShown(true);
    CHECK(Within(kBusy, [&] { return s.engine.Preview() && s.engine.Preview()->i420[0] == kWhite; }));

    s.camera.SetInstalled(true);
    s.Start(); // And it can be tried again.
    CHECK_EQ(s.engine.Now().problem, std::string());
}

TEST(a_camera_that_is_gone_is_told_and_the_window_goes_on)
{
    Setup s;
    s.ShowWhite();
    s.Start();
    s.camera.SetRead(true);
    s.engine.SetWindowShown(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kWhite && s.engine.Preview(); }));
    s.camera.SetGone();
    CHECK(Within(kBusy, [&] { return !s.engine.Now().camera; }));
    CHECK_EQ(s.engine.Now().problem, std::string("The DeskCam camera is gone. Start it again in the menu."));
    CHECK(!s.camera.Open());
    CHECK(Within(kBusy, [&] { return s.engine.Preview() != nullptr; }));
}

TEST(the_end_leaves_black_and_takes_the_camera_away)
{
    MadeUpCamera camera;
    const auto image = std::make_shared<Image>(Image{ std::make_unique<uint8_t[]>(16), { 2, 2 } });
    std::memset(image->bgra.get(), 255, 16);
    {
        Engine engine(camera.Opener(), [&] { return image; }, k720, [] {});
        engine.StartCamera();
        CHECK(Within(kBusy, [&] { return camera.Open(); }));
        camera.SetRead(true);
        CHECK(Within(kBusy, [&] { return camera.Middle() == kWhite; }));
    }
    CHECK(!camera.Open());
    CHECK_EQ(camera.Middle(), kBlack);
}

TEST(a_received_picture_takes_the_place_of_the_source_which_then_rests)
{
    Setup s;
    s.ShowWhite();
    s.Start();
    s.engine.SetWindowShown(true);
    s.camera.SetRead(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kWhite && s.engine.Preview(); }));
    s.engine.SetReceiving(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kBlack && s.engine.Preview()->i420[0] == kBlack; })); // Until one comes.
    const int asked = s.asked;

    s.engine.Show(Received(k720, 99));
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == 99 && s.engine.Preview()->i420[0] == 99; }));
    const int before = s.camera.Written();
    CHECK(Within(kBusy, [&] { return s.camera.Written() > before + 5; })); // It stays, and the app gets it again and again.
    CHECK_EQ(s.camera.Middle(), 99);
    s.engine.Show(Received(k1080, 99)); // Not what the camera has now.
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kBlack; }));
    s.engine.Show(Received(k720, 99));
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == 99; }));
    s.engine.Show(nullptr);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kBlack && s.engine.Preview()->i420[0] == kBlack; }));
    CHECK_EQ(s.asked.load(), asked);

    s.engine.Show(Received(k720, 99));
    s.engine.SetReceiving(false);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kWhite; }));
    s.engine.Show(Received(k720, 99)); // One that was on its way.
    s.engine.SetReceiving(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kBlack; }));
    std::this_thread::sleep_for(200ms);
    CHECK_EQ(s.camera.Middle(), kBlack); // Never the picture of before.
}

TEST(received_pictures_are_shown_at_once_and_each_one_once)
{
    Setup s;
    s.Start();
    s.engine.SetReceiving(true);
    s.camera.SetRead(true);
    CHECK(Within(kBusy, [&] { return s.camera.Middle() == kBlack; }));
    CHECK(check::OneOfThree([&] {
        // Other programs can hold up any one picture, so this looks at the middle one of the waits.
        std::vector<Clock::duration> waits;
        const int before = s.camera.Written();
        auto due = Clock::now();
        for (int i = 0; i < 60; ++i, due += 33ms) {
            std::this_thread::sleep_until(due);
            const auto picture = Received(k720, uint8_t(20 + i));
            const auto shown = Clock::now();
            s.engine.Show(picture);
            CHECK(Within(kBusy, [&] { return s.camera.Middle() == 20 + i; }));
            waits.push_back(Clock::now() - shown);
        }
        const int written = s.camera.Written() - before;
        std::sort(waits.begin(), waits.end());
        std::printf("      shown after %.1f ms, %d written of 60\n", std::chrono::duration<double, std::milli>(waits[30]).count(), written);
        CHECK(written >= 60);
        return waits[30] < 10ms && written <= 66;
    }));
}

TEST(it_says_in_which_size_the_picture_is_made)
{
    Setup s;
    CHECK(s.engine.Now().size == k720);
    s.Start();
    s.engine.SetSize(k1080);
    CHECK(Within(kBusy, [&] { return s.engine.Now().size == k1080; }));
    s.camera.SetRead(true);
    CHECK(Within(kBusy, [&] { return s.engine.Now().read; }));
    s.engine.SetSize(k720);
    CHECK(Within(kBusy, [&] { return s.engine.Now().waits; }));
    CHECK(s.engine.Now().size == k1080);
}

int main(int argc, char** argv) { return check::RunAll(argc > 1 ? argv[1] : ""); }
