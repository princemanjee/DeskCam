#include "composer.h"

#include <algorithm>
#include <libyuv/scale.h>

namespace deskcam {

namespace {
// BT.709 in video range, times 65536. Each row of the two colours adds up to nothing, so grey stays grey.
constexpr int kYr = 11966, kYg = 40254, kYb = 4064;
constexpr int kUr = -6596, kUg = -22189, kUb = 28785;
constexpr int kVr = 28785, kVg = -26146, kVb = -2639;

// Not by the library: its SplitARGBPlane without a fourth plane writes past a buffer of its own at some widths.
void Split(const Picture& source, uint8_t* planes)
{
    const size_t width = source.size.width, area = width * source.size.height;
    for (size_t y = 0; y < source.size.height; ++y) {
        const uint8_t* in = source.bgra + y * source.stride;
        uint8_t* b = planes + y * width;
        uint8_t* g = b + area;
        uint8_t* r = g + area;
        for (size_t x = 0; x < width; ++x) b[x] = in[x * 4], g[x] = in[x * 4 + 1], r[x] = in[x * 4 + 2];
    }
}

// `bgr` is one plane after the other, each of the size of `place`.
void ToI420(const uint8_t* bgr, const Rect& place, uint8_t* i420, Size frame)
{
    const size_t width = place.width, area = width * place.height;
    uint8_t* const luma = i420;
    uint8_t* const cb = luma + size_t(frame.width) * frame.height;
    uint8_t* const cr = cb + size_t(frame.width) * frame.height / 4;
    for (size_t y = 0; y < place.height; ++y) {
        const uint8_t* b = bgr + y * width;
        const uint8_t* g = b + area;
        const uint8_t* r = g + area;
        uint8_t* out = luma + (place.y + y) * frame.width + place.x;
        for (size_t x = 0; x < width; ++x)
            out[x] = uint8_t((kYb * b[x] + kYg * g[x] + kYr * r[x] + (16 << 16) + (1 << 15)) >> 16);
    }
    for (size_t y = 0; y < place.height / 2; ++y) {
        const uint8_t* plane = bgr + y * 2 * width;
        const auto sum = [&](size_t colour, size_t x) {
            const uint8_t* p = plane + colour * area + x * 2;
            return p[0] + p[1] + p[width] + p[width + 1];
        };
        const size_t row = (place.y / 2 + y) * (frame.width / 2) + place.x / 2;
        for (size_t x = 0; x < width / 2; ++x) {
            const int b = sum(0, x), g = sum(1, x), r = sum(2, x);
            // The sum of four pixels, so two bits more.
            cb[row + x] = uint8_t((kUb * b + kUg * g + kUr * r + (128 << 18) + (1 << 17)) >> 18);
            cr[row + x] = uint8_t((kVb * b + kVg * g + kVr * r + (128 << 18) + (1 << 17)) >> 18);
        }
    }
}
}

std::vector<uint8_t> BlackI420(Size size)
{
    const size_t luma = size_t(size.width) * size.height;
    std::vector<uint8_t> black(luma * 3 / 2, 128);
    std::fill_n(black.begin(), luma, uint8_t(16));
    return black;
}

Composer::Composer(Size out) : out_(out) {}

std::span<const uint8_t> Composer::Compose(const Picture& source)
{
    i420_ = BlackI420(out_);
    const Rect place = source.bgra ? FitRect(source.size, out_) : Rect{};
    if (!place.width) return i420_;

    // Colour by colour: the library's scaler for whole pixels takes one pixel of three at a third of the size, and
    // leaves out the two between. The one for planes takes the mean of all.
    const int width = int(source.size.width), height = int(source.size.height);
    const size_t from = size_t(width) * height, to = size_t(place.width) * place.height;
    planes_.resize(from * 3);
    scaled_.resize(to * 3);
    Split(source, planes_.data());
    for (size_t colour = 0; colour < 3; ++colour)
        if (libyuv::ScalePlane(&planes_[colour * from], width, width, height, &scaled_[colour * to], int(place.width),
                               int(place.width), int(place.height), libyuv::kFilterBox))
            return i420_;
    ToI420(scaled_.data(), place, i420_.data(), out_);
    return i420_;
}

}
