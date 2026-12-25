// The finished picture, to the pixel. The expected values are those of BT.709 in video range, written out here
// and not computed.
#include "../../tests/check.h"
#include "composer.h"

#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

using namespace deskcam;

namespace {
struct Bgr {
    uint8_t b, g, r;
};
struct Yuv {
    int y, u, v;
    bool operator==(const Yuv&) const = default;
};
std::ostream& operator<<(std::ostream& s, const Yuv& c) { return s << c.y << ' ' << c.u << ' ' << c.v; }

constexpr Bgr kWhite{ 255, 255, 255 }, kRed{ 0, 0, 255 }, kGreen{ 0, 255, 0 }, kBlue{ 255, 0, 0 };
constexpr Yuv kBlackYuv{ 16, 128, 128 }, kWhiteYuv{ 235, 128, 128 };
constexpr Yuv kRedYuv{ 63, 102, 240 }, kGreenYuv{ 173, 42, 26 }, kBlueYuv{ 32, 240, 118 };

// A source, with bytes after each row that are not part of it.
struct Source {
    explicit Source(Size s, Bgr fill = {}) : size(s), stride(s.width * 4 + 12), bytes(stride * s.height, 0x5A)
    {
        Fill({ 0, 0, s.width, s.height }, fill);
    }

    void Fill(Rect r, Bgr c)
    {
        for (uint32_t y = r.y; y < r.y + r.height; ++y)
            for (uint32_t x = r.x; x < r.x + r.width; ++x) {
                uint8_t* p = &bytes[y * stride + x * 4];
                p[0] = c.b, p[1] = c.g, p[2] = c.r, p[3] = uint8_t(x); // The fourth byte means nothing.
            }
    }

    Picture View() const { return { bytes.data(), stride, size }; }

    Size size;
    uint32_t stride;
    std::vector<uint8_t> bytes;
};

Yuv At(std::span<const uint8_t> i420, Size s, uint32_t x, uint32_t y)
{
    const size_t luma = size_t(s.width) * s.height, chroma = luma / 4;
    const size_t at = size_t(y / 2) * (s.width / 2) + x / 2;
    return { i420[size_t(y) * s.width + x], i420[luma + at], i420[luma + chroma + at] };
}

// Every pixel in `r` is `want`, give or take `off` levels.
void CheckArea(std::span<const uint8_t> i420, Size s, Rect r, Yuv want, int off = 0)
{
    for (uint32_t y = r.y; y < r.y + r.height; ++y)
        for (uint32_t x = r.x; x < r.x + r.width; ++x)
            if (const Yuv got = At(i420, s, x, y);
                std::abs(got.y - want.y) > off || std::abs(got.u - want.u) > off || std::abs(got.v - want.v) > off) {
                std::ostringstream text;
                text << x << ',' << y << " is " << got << ", want " << want;
                check::Fail(__FILE__, __LINE__, text.str());
            }
}
}

TEST(no_picture_is_black)
{
    Composer composer({ 1280, 720 });
    const auto out = composer.Compose({});
    CHECK_EQ(out.size(), size_t(1382400));
    CheckArea(out, { 1280, 720 }, { 0, 0, 1280, 720 }, kBlackYuv);
}

TEST(colours_are_bt709_in_video_range)
{
    const struct { Bgr in; Yuv out; } colours[] = {
        { {}, kBlackYuv }, { kWhite, kWhiteYuv }, { kRed, kRedYuv }, { kGreen, kGreenYuv }, { kBlue, kBlueYuv },
        { { 0, 255, 255 }, { 219, 16, 138 } },   // yellow
        { { 255, 255, 0 }, { 188, 154, 16 } },   // cyan
        { { 255, 0, 255 }, { 78, 214, 230 } },   // magenta
        { { 128, 128, 128 }, { 126, 128, 128 } } // grey
    };
    const Size size{ 64, 36 };
    Composer composer(size);
    for (const auto& c : colours) CheckArea(composer.Compose(Source(size, c.in).View()), size, { 0, 0, 64, 36 }, c.out);
}

TEST(a_picture_of_the_same_size_keeps_every_pixel)
{
    const Size size{ 64, 36 };
    Source source(size);
    source.Fill({ 11, 7, 1, 1 }, kWhite);
    Composer composer(size);
    const auto out = composer.Compose(source.View());
    for (uint32_t y = 0; y < size.height; ++y)
        for (uint32_t x = 0; x < size.width; ++x) CHECK_EQ(int(out[y * size.width + x]), x == 11 && y == 7 ? 235 : 16);
}

TEST(colour_is_the_mean_of_two_by_two_pixels)
{
    // Left half red, right half blue, with the border in the middle of a block of 2x2.
    const Size size{ 64, 36 };
    Source source(size, kRed);
    source.Fill({ 33, 0, 31, 36 }, kBlue);
    Composer composer(size);
    const auto out = composer.Compose(source.View());
    CheckArea(out, size, { 0, 0, 32, 36 }, kRedYuv);
    CheckArea(out, size, { 34, 0, 30, 36 }, kBlueYuv);
    CHECK_EQ(At(out, size, 32, 0), (Yuv{ 63, 171, 179 }));
    CHECK_EQ(At(out, size, 33, 0), (Yuv{ 32, 171, 179 }));
}

TEST(a_tall_picture_has_black_bars_left_and_right)
{
    const Size size{ 1280, 720 };
    Composer composer(size);
    const auto out = composer.Compose(Source({ 500, 1000 }, kGreen).View());
    CheckArea(out, size, { 0, 0, 460, 720 }, kBlackYuv);
    CheckArea(out, size, { 460, 0, 360, 720 }, kGreenYuv);
    CheckArea(out, size, { 820, 0, 460, 720 }, kBlackYuv);
}

TEST(a_wide_picture_has_black_bars_above_and_below)
{
    const Size size{ 1280, 720 };
    Composer composer(size);
    const auto out = composer.Compose(Source({ 2000, 500 }, kRed).View());
    CheckArea(out, size, { 0, 0, 1280, 200 }, kBlackYuv);
    CheckArea(out, size, { 0, 200, 1280, 320 }, kRedYuv);
    CheckArea(out, size, { 0, 520, 1280, 200 }, kBlackYuv);
}

TEST(nothing_of_the_picture_before_stays)
{
    const Size size{ 1280, 720 };
    Composer composer(size);
    composer.Compose(Source({ 1280, 720 }, kWhite).View());
    CheckArea(composer.Compose(Source({ 500, 1000 }, kGreen).View()), size, { 0, 0, 460, 720 }, kBlackYuv);
    CheckArea(composer.Compose({}), size, { 0, 0, 1280, 720 }, kBlackYuv);
}

TEST(a_small_picture_is_scaled_up_with_sharp_places)
{
    // Quarters of four colours, ten times larger: each is where it belongs, away from the soft borders.
    Source source({ 128, 72 }, kWhite);
    source.Fill({ 64, 0, 64, 36 }, kRed);
    source.Fill({ 0, 36, 64, 36 }, kGreen);
    source.Fill({ 64, 36, 64, 36 }, kBlue);
    const Size size{ 1280, 720 };
    Composer composer(size);
    const auto out = composer.Compose(source.View());
    CheckArea(out, size, { 0, 0, 630, 350 }, kWhiteYuv);
    CheckArea(out, size, { 650, 0, 630, 350 }, kRedYuv);
    CheckArea(out, size, { 0, 370, 630, 350 }, kGreenYuv);
    CheckArea(out, size, { 650, 370, 630, 350 }, kBlueYuv);
}

TEST(thin_lines_do_not_vanish_when_scaled_down)
{
    // One white column in every `n`: the mean is 255 / n everywhere, wherever the line falls in its group.
    const Size size{ 128, 72 };
    Composer composer(size);
    const struct { uint32_t n; int y; } cases[] = { { 2, 126 }, { 3, 89 }, { 4, 71 }, { 5, 60 } };
    for (const auto& [n, y] : cases)
        for (uint32_t phase = 0; phase < n; ++phase) {
            Source source({ size.width * n, size.height * n });
            for (uint32_t x = phase; x < source.size.width; x += n) source.Fill({ x, 0, 1, source.size.height }, kWhite);
            const auto out = composer.Compose(source.View());
            for (uint32_t x = 0; x < size.width; ++x) {
                const int got = out[size_t(36) * size.width + x];
                if (std::abs(got - y) > 1)
                    check::Fail(__FILE__, __LINE__, "1 of " + std::to_string(n) + ", line " + std::to_string(phase) + ": got "
                        + std::to_string(got) + ", want " + std::to_string(y));
            }
        }
}

TEST(any_odd_size_fits_without_reading_outside)
{
    // Built with the address sanitizer in the tests, so a read outside ends the program.
    const Size size{ 128, 72 };
    Composer composer(size);
    for (uint32_t w : { 1u, 2u, 3u, 77u, 129u, 641u })
        for (uint32_t h : { 1u, 2u, 3u, 55u, 73u, 361u }) {
            const auto out = composer.Compose(Source({ w, h }, kGreen).View());
            // Where many pixels become one, the library rounds their mean down, by one level at most.
            CheckArea(out, size, FitRect({ w, h }, size), kGreenYuv, 1);
        }
}

int main(int argc, char** argv) { return check::RunAll(argc > 1 ? argv[1] : ""); }
