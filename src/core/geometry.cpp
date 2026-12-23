#include "core/geometry.h"

#include <algorithm>

namespace deskcam {

namespace {
uint32_t EvenAtLeast2(uint64_t v, uint32_t max)
{
    return std::clamp<uint32_t>(static_cast<uint32_t>(v) & ~1u, 2u, max);
}
}

Rect FitRect(Size source, Size frame)
{
    if (!source.width || !source.height || frame.width < 2 || frame.height < 2) return {};

    const uint64_t sw = source.width, sh = source.height;
    uint64_t w = frame.width, h = frame.height;
    if (sw * frame.height >= sh * frame.width)
        h = (sh * frame.width + sw / 2) / sw;
    else
        w = (sw * frame.height + sh / 2) / sh;

    Rect r;
    r.width = EvenAtLeast2(w, frame.width);
    r.height = EvenAtLeast2(h, frame.height);
    r.x = ((frame.width - r.width) / 2) & ~1u;
    r.y = ((frame.height - r.height) / 2) & ~1u;
    return r;
}

}
