// The same cases as mac/Tests/DeskCamCoreTests/CameraTests.swift.
#include "check.h"
#include "core/camera_format.h"

using namespace deskcam;

namespace {
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };

int Best(const std::vector<CameraFormat>& formats, Size frame)
{
    const auto best = BestFormat(formats, frame);
    return best ? int(*best) : -1;
}
}

TEST(thirty_a_second_goes_before_size) { CHECK_EQ(Best({ { k1080, 15 }, { { 640, 480 }, 30 } }, k1080), 1); }
TEST(a_camera_of_29_97_counts_as_thirty) { CHECK_EQ(Best({ { { 640, 480 }, 30 }, { k720, 29.97 } }, k720), 1); }
TEST(without_thirty_the_fastest_wins)
{
    CHECK_EQ(Best({ { k1080, 10 }, { { 640, 480 }, 20 }, { k720, 15 } }, k720), 1);
}
TEST(large_enough_goes_before_shape) { CHECK_EQ(Best({ { { 1024, 576 }, 30 }, { { 1600, 1200 }, 30 } }, k720), 1); }
TEST(both_sides_must_be_large_enough) { CHECK_EQ(Best({ { { 1920, 640 }, 30 }, { k720, 30 } }, k720), 1); }
TEST(wide_goes_before_other_shapes)
{
    CHECK_EQ(Best({ { { 1280, 960 }, 30 }, { k1080, 30 } }, k720), 1);
    CHECK_EQ(Best({ { { 1280, 768 }, 30 }, { { 1366, 768 }, 30 } }, k720), 1); // Meant as 16:9.
    CHECK_EQ(Best({ { { 2048, 1080 }, 30 }, { { 2560, 1440 }, 30 } }, k1080), 1);
}
TEST(the_smallest_that_is_large_enough_and_else_the_largest)
{
    const std::vector<CameraFormat> all{ { { 640, 360 }, 30 }, { { 3840, 2160 }, 30 }, { k1080, 30 }, { k720, 30 } };
    CHECK_EQ(Best(all, k720), 3);
    CHECK_EQ(Best(all, k1080), 2);
    CHECK_EQ(Best({ all[0], all[3] }, k1080), 1);
}
TEST(the_rate_nearest_to_thirty) { CHECK_EQ(Best({ { k720, 60 }, { k720, 15 }, { k720, 50 } }, k720), 2); }
TEST(uncompressed_only_when_all_else_is_equal)
{
    CHECK_EQ(Best({ { k720, 30, true }, { k720, 30 }, { k720, 60 } }, k720), 1);
    CHECK_EQ(Best({ { k720, 30, true }, { k720, 60 } }, k720), 0);
}
TEST(a_camera_without_formats_gives_none)
{
    CHECK_EQ(Best({}, k720), -1);
    CHECK_EQ(Best({ { {}, 30 }, { k720, 0 } }, k720), -1);
}

TEST(our_own_camera_is_known_by_its_name)
{
    for (const auto* ours : { L"DeskCam", L"DeskCam test copy", L"DeskCam (Windows Virtual Camera)", L"DeskCam test copy (2)" }) CHECK(IsOwnCamera(ours));
    for (const auto* other : { L"DeskCamera", L"DeskCam Pro", L"My DeskCam", L"Built-in camera", L"" }) CHECK(!IsOwnCamera(other));
}
