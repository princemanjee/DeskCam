// What can be shown of the camera device without having one. The device itself: loopback_tests.cpp.
#include "../../tests/check.h"
#include "frame_clock.h"
#include "loopback.h"

#include <filesystem>
#include <fstream>
#include <unistd.h>

using namespace deskcam;
using namespace std::chrono_literals;

TEST(thirty_pictures_a_second_without_drift)
{
    const FrameClock::Time start{};
    FrameClock clock(start);
    auto now = start;
    for (int i = 0; i < 3000; ++i) now = clock.Next(now + 5ms); // The work of a picture takes a while.
    CHECK(now >= start + 100s && now < start + 100s + 1us);
}

TEST(missed_pictures_are_left_out)
{
    const FrameClock::Time start{};
    FrameClock clock(start);
    const auto late = clock.Next(start) + 1s;
    const auto next = clock.Next(late), after = clock.Next(next);
    CHECK(next > late && next <= late + 34ms);
    CHECK(after - next > 33ms && after - next < 34ms);
}

TEST(without_a_camera_the_user_is_told_what_to_run)
{
    const auto folder = std::filesystem::temp_directory_path() / ("deskcam-" + std::to_string(getpid()));
    std::filesystem::create_directory(folder);
    std::ofstream(folder / "video0") << "not a device";
    const auto found = FindCamera("DeskCam", folder.string());
    std::filesystem::remove_all(folder);
    CHECK_EQ(found.path, std::string());
    CHECK_EQ(found.problem, std::string("The DeskCam camera is not installed. Run "
                                        "sudo apt install linux-main-modules-v4l2loopback-$(uname -r), then restart."));
}

TEST(a_device_that_cannot_be_opened_is_a_problem_and_not_a_crash)
{
    std::string problem;
    CHECK(!Loopback::Open("/dev/null", { 1280, 720 }, problem));
    CHECK(!problem.empty());
    problem.clear();
    CHECK(!Loopback::Open("/nowhere", { 1280, 720 }, problem));
    CHECK(!problem.empty());
}

int main(int argc, char** argv) { return check::RunAll(argc > 1 ? argv[1] : ""); }
