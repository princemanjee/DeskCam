// Makes the finished picture of a source: scaled, centred on black, I420 in BT.709 and video range.
#pragma once
#include "core/geometry.h"

#include <cstdint>
#include <span>
#include <vector>

namespace deskcam {

// The visible part of a source, somewhere in its memory. Four bytes a pixel: blue, green, red and one that is ignored.
struct Picture {
    const uint8_t* bgra = nullptr;
    uint32_t stride = 0; // Bytes from one row to the next.
    Size size;
};

// One black picture: the brightness of all pixels, then the two colour planes of a quarter each.
std::vector<uint8_t> BlackI420(Size size);

// One for each way out, because each has its own size. Width and height must be even.
class Composer {
public:
    explicit Composer(Size out);

    // The finished picture, or black when there is none. It stays valid until the next call.
    std::span<const uint8_t> Compose(const Picture& source);

private:
    Size out_;
    std::vector<uint8_t> planes_, scaled_, i420_;
};

}
