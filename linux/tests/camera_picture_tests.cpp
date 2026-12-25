// The formats of cameras, to the pixel. With the sanitizers, so that a read outside of a picture ends the test.
#include "../../tests/check.h"
#include "camera_picture.h"
#include "jpeg.h"

#include <algorithm>
#include <vector>

using namespace deskcam;

namespace {
struct Yuv {
    uint8_t y, u, v;
};
struct Bgr {
    int b, g, r;
};
// What red, green and blue are in BT.601 and BT.709, both from 16 to 235.
constexpr Yuv kRed601{ 82, 90, 240 }, kGreen601{ 145, 54, 34 }, kBlue601{ 41, 240, 110 }, kRed709{ 63, 102, 240 }, kBlue709{ 32, 240, 118 };

// A picture of one colour in a memory of exactly its size.
struct Made {
    Made(CameraPixels pixels, Size size, Yuv c, uint32_t gap = 0)
    {
        const uint32_t half = (size.width + 1) / 2, rows = (size.height + 1) / 2;
        const auto plane = [&](uint32_t row, uint32_t count, std::vector<uint8_t> pattern) {
            for (uint32_t y = 0; y < count; ++y)
                for (uint32_t x = 0; x < row + (y + 1 < count || pixels != CameraPixels::Yuy2 ? gap : 0); ++x)
                    bytes.push_back(x < row ? pattern[x % pattern.size()] : 77);
        };
        if (pixels == CameraPixels::Yuy2) plane(half * 4, size.height, { c.y, c.u, c.y, c.v });
        if (pixels == CameraPixels::Nv12) plane(size.width, size.height, { c.y }), plane(half * 2, rows, { c.u, c.v });
        if (pixels == CameraPixels::I420) {
            plane(size.width, size.height, { c.y });
            gap /= 2;
            plane(half, rows, { c.u });
            plane(half, rows, { c.v });
        }
        picture.pixels = pixels, picture.size = size;
        const uint32_t row = pixels == CameraPixels::Yuy2 ? half * 4 : size.width;
        picture.planes[0] = { bytes.data(), bytes.size(), picture.pixels == CameraPixels::I420 ? row + gap * 2 : row + gap };
    }
    std::vector<uint8_t> bytes;
    CameraPicture picture;
};

void Expect(const CameraPicture& picture, Bgr want, int line)
{
    std::vector<uint8_t> bgra(size_t(picture.size.width) * picture.size.height * 4);
    if (!ToBgra(picture, bgra.data())) check::Fail(__FILE__, line, "it is said not to be whole");
    for (size_t i = 0; i < bgra.size(); i += 4)
        if (std::abs(bgra[i] - want.b) > 3 || std::abs(bgra[i + 1] - want.g) > 3 || std::abs(bgra[i + 2] - want.r) > 3)
            check::Fail(__FILE__, line, "pixel " + std::to_string(i / 4) + " is " + std::to_string(bgra[i]) + " "
                                            + std::to_string(bgra[i + 1]) + " " + std::to_string(bgra[i + 2]));
}

std::vector<uint8_t> Jpeg(Size size, Bgr c) { return deskcam::Jpeg(size, uint8_t(c.r), uint8_t(c.g), uint8_t(c.b)); }
constexpr CameraPixels kPlain[] = { CameraPixels::Yuy2, CameraPixels::Nv12, CameraPixels::I420 };
}

TEST(each_format_has_its_colours)
{
    for (const auto pixels : kPlain)
        for (const Size size : { Size{ 640, 360 }, { 34, 6 }, { 1920, 1080 } }) {
            Expect(Made(pixels, size, kRed601).picture, { 0, 0, 255 }, __LINE__);
            Expect(Made(pixels, size, kGreen601).picture, { 0, 255, 0 }, __LINE__);
            Expect(Made(pixels, size, kBlue601).picture, { 255, 0, 0 }, __LINE__);
            Expect(Made(pixels, size, { 235, 128, 128 }).picture, { 255, 255, 255 }, __LINE__);
            Expect(Made(pixels, size, { 16, 128, 128 }).picture, { 0, 0, 0 }, __LINE__);
        }
}

TEST(a_camera_that_says_its_colours_is_believed)
{
    for (const auto pixels : kPlain) {
        Made red(pixels, { 64, 36 }, kRed709), blue(pixels, { 64, 36 }, kBlue709), grey(pixels, { 64, 36 }, { 100, 128, 128 });
        red.picture.bt709 = blue.picture.bt709 = true;
        Expect(red.picture, { 0, 0, 255 }, __LINE__);
        Expect(blue.picture, { 243, 0, 0 }, __LINE__); // libyuv has no more blue than this in BT.709.
        grey.picture.full = true;
        Expect(grey.picture, { 100, 100, 100 }, __LINE__);
        grey.picture.bt709 = true;
        Expect(grey.picture, { 100, 100, 100 }, __LINE__);
    }
}

TEST(nothing_is_mirrored_or_turned)
{
    const Size size{ 64, 36 };
    for (const auto pixels : kPlain) {
        Made made(pixels, size, { 16, 128, 128 });
        const uint32_t step = pixels == CameraPixels::Yuy2 ? 2 : 1;
        for (uint32_t y = 0; y < 18; ++y)
            for (uint32_t x = 0; x < 32; ++x) made.bytes[y * size.width * step + x * step] = 235; // The quarter at the top left.
        std::vector<uint8_t> bgra(64 * 36 * 4);
        CHECK(ToBgra(made.picture, bgra.data()));
        for (uint32_t y = 0; y < 36; ++y)
            for (uint32_t x = 0; x < 64; ++x) CHECK_EQ(int(bgra[(y * 64 + x) * 4]), x < 32 && y < 18 ? 255 : 0);
    }
}

TEST(bytes_after_each_row_are_left_out)
{
    for (const auto pixels : kPlain) Expect(Made(pixels, { 64, 36 }, kRed601, 32).picture, { 0, 0, 255 }, __LINE__);
}

TEST(odd_sizes_are_no_harm)
{
    for (const auto pixels : kPlain) Expect(Made(pixels, { 33, 17 }, kGreen601).picture, { 0, 255, 0 }, __LINE__);
}

TEST(planes_can_be_in_places_of_their_own)
{
    const Size size{ 64, 36 };
    const std::vector<uint8_t> y(64 * 36, kRed601.y), u(32 * 18, kRed601.u), v(32 * 18, kRed601.v);
    std::vector<uint8_t> uv;
    for (size_t i = 0; i < u.size(); ++i) uv.push_back(kRed601.u), uv.push_back(kRed601.v);
    Expect({ CameraPixels::I420, size, { { y.data(), y.size(), 64 }, { u.data(), u.size(), 32 }, { v.data(), v.size(), 32 } } }, { 0, 0, 255 }, __LINE__);
    Expect({ CameraPixels::Nv12, size, { { y.data(), y.size(), 64 }, { uv.data(), uv.size(), 64 } } }, { 0, 0, 255 }, __LINE__);
}

TEST(four_bytes_a_pixel_stay_as_they_are)
{
    std::vector<uint8_t> bytes;
    for (int i = 0; i < 64 * 36; ++i) bytes.insert(bytes.end(), { 10, 20, 30, 0 });
    Expect({ CameraPixels::Bgrx, { 64, 36 }, { { bytes.data(), bytes.size(), 256 } } }, { 10, 20, 30 }, __LINE__);
}

TEST(packed_pictures_are_unpacked)
{
    for (const Bgr c : { Bgr{ 0, 0, 254 }, { 255, 255, 255 }, { 0, 0, 0 }, { 200, 90, 40 } }) {
        const auto bytes = Jpeg({ 640, 360 }, c);
        Expect({ CameraPixels::Mjpg, { 640, 360 }, { { bytes.data(), bytes.size(), 0 } } }, c, __LINE__);
    }
}

TEST(a_picture_that_is_cut_off_is_none)
{
    std::vector<uint8_t> bgra(64 * 36 * 4);
    for (const auto pixels : kPlain) {
        Made made(pixels, { 64, 36 }, kRed601);
        const size_t all = made.bytes.size();
        for (const size_t bytes : { all - 1, all / 2, size_t(1), size_t(0) }) {
            made.bytes.resize(bytes);
            made.bytes.shrink_to_fit(); // So that a read behind it is seen.
            made.picture.planes[0].data = made.bytes.data();
            made.picture.planes[0].bytes = bytes;
            CHECK(!ToBgra(made.picture, bgra.data()));
        }
        CHECK(!ToBgra({ pixels, { 64, 36 }, {} }, bgra.data()));
        CHECK(!ToBgra({ pixels, {}, {} }, bgra.data()));
        Made narrow(pixels, { 64, 36 }, kRed601);
        narrow.picture.planes[0].stride = 10;
        CHECK(!ToBgra(narrow.picture, bgra.data()));
    }
}

TEST(broken_packed_pictures_are_no_harm)
{
    const auto whole = Jpeg({ 64, 36 }, { 200, 90, 40 });
    std::vector<uint8_t> bgra(64 * 36 * 4);
    for (size_t bytes = 0; bytes < whole.size(); bytes += 7) {
        const std::vector<uint8_t> part(whole.begin(), whole.begin() + long(bytes));
        ToBgra({ CameraPixels::Mjpg, { 64, 36 }, { { part.data(), part.size(), 0 } } }, bgra.data());
    }
    for (size_t at = 0; at < whole.size(); ++at) {
        auto other = whole;
        other[at] ^= 0x55;
        ToBgra({ CameraPixels::Mjpg, { 64, 36 }, { { other.data(), other.size(), 0 } } }, bgra.data());
    }
    // One of another size than was agreed.
    const auto large = Jpeg({ 640, 360 }, { 0, 0, 0 });
    CHECK(!ToBgra({ CameraPixels::Mjpg, { 64, 36 }, { { large.data(), large.size(), 0 } } }, bgra.data()));
}

int main(int argc, char** argv) { return check::RunAll(argc > 1 ? argv[1] : ""); }
