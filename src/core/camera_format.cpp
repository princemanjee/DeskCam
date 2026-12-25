#include "core/camera_format.h"

#include "core/camera_ids.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>

namespace deskcam {

std::optional<size_t> BestFormat(const std::vector<CameraFormat>& formats, Size frame)
{
    constexpr double kEnough = 29; // 29.97 counts as 30.
    // The rules in their order; the smallest wins.
    const auto rank = [&](const CameraFormat& f) {
        const double width = f.size.width, height = f.size.height;
        const bool large = f.size.width >= frame.width && f.size.height >= frame.height;
        const bool wide = std::abs(width / height - 16.0 / 9) < 0.02; // 1366x768 and 1920x1088 are meant as 16:9 too.
        return std::tuple(-std::min(f.rate, kEnough), !large, !wide, large ? width * height : -width * height,
            std::abs(f.rate - kFramesPerSecond), f.compressed);
    };
    std::optional<size_t> best;
    for (size_t i = 0; i < formats.size(); ++i) {
        const auto& f = formats[i];
        if (!f.size.width || !f.size.height || !(f.rate > 0)) continue;
        if (!best || rank(f) < rank(formats[*best])) best = i;
    }
    return best;
}

bool IsOwnCamera(std::wstring_view name)
{
    for (const std::wstring ours : { L"DeskCam", L"DeskCam test copy" })
        if (name == ours || name.starts_with(ours + L" (")) return true;
    return false;
}

}
