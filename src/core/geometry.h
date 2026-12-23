#pragma once
#include <cstdint>

namespace deskcam {

struct Size {
    uint32_t width = 0;
    uint32_t height = 0;
    bool operator==(const Size&) const = default;
};

struct Rect {
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool operator==(const Rect&) const = default;
};

// The largest centred rectangle in `frame` that keeps the aspect of `source`.
// Every edge is even, as NV12 needs. An empty source gives an empty rectangle.
Rect FitRect(Size source, Size frame);

constexpr uint32_t Nv12Bytes(Size s) { return s.width * s.height * 3 / 2; }

}
