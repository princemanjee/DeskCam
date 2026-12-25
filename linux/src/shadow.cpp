#include "shadow.h"

#include <cstddef>

namespace deskcam {

namespace {
// How many of `count` pixels, `step` bytes apart, come before the first one that is not see-through.
uint32_t Before(const uint8_t* alpha, ptrdiff_t step, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i)
        if (alpha[ptrdiff_t(i) * step] == 255) return i;
    return 0;
}
}

Rect WithoutShadow(const Picture& picture, const Rect& crop)
{
    if (!crop.width || !crop.height) return crop;
    const ptrdiff_t row = picture.stride;
    const auto alpha = [&](uint32_t x, uint32_t y) { return picture.bgra + y * row + size_t(x) * 4 + 3; };
    const uint32_t right = crop.x + crop.width - 1, bottom = crop.y + crop.height - 1;
    const uint32_t middleX = crop.x + crop.width / 2, middleY = crop.y + crop.height / 2;

    // Both ways along a line stop at a pixel of the window, so what they cut never overlaps.
    const uint32_t fromLeft = Before(alpha(crop.x, middleY), 4, crop.width);
    const uint32_t fromRight = Before(alpha(right, middleY), -4, crop.width);
    const uint32_t fromTop = Before(alpha(middleX, crop.y), row, crop.height);
    const uint32_t fromBottom = Before(alpha(middleX, bottom), -row, crop.height);
    return { crop.x + fromLeft, crop.y + fromTop, crop.width - fromLeft - fromRight,
             crop.height - fromTop - fromBottom };
}

}
