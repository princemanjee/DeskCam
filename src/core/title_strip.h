// The height of a title bar that a window draws itself, as Chrome and Discord do.
#pragma once
#include "core/geometry.h"

#include <functional>
#include <optional>

namespace deskcam {

// What the window says is at a point of its content (WM_NCHITTEST). Empty: it does not answer.
using HitTest = std::function<std::optional<intptr_t>(uint32_t x, uint32_t y)>;

// Windows asks a window which points drag it and which are its caption buttons. The same
// question, asked down some columns, shows how far its title bar reaches. Empty when the
// window does not answer, or names no title bar of a believable height.
std::optional<uint32_t> TitleStripHeight(Size content, uint32_t dpi, const HitTest& hit);

}
