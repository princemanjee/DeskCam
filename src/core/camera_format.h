// Which of a camera's formats to take, and which cameras are never offered. The rules: docs/spec.md, "A camera as the source".
#pragma once
#include "core/geometry.h"

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace deskcam {

// One of the formats a camera offers, with its pictures a second.
struct CameraFormat {
    Size size;
    double rate = 0;
    bool compressed = false;
};

// The index of the best format for a frame of this size. Empty when there is none.
std::optional<size_t> BestFormat(const std::vector<CameraFormat>& formats, Size frame);

// DeskCam's own camera, or that of its test copy: showing it would be a loop. Windows adds " (...)" to the name.
bool IsOwnCamera(std::wstring_view name);

}
