// Which part of a captured window is its content, without the title bar and frame.
#pragma once
#include "core/geometry.h"

#include <optional>
#include <vector>

namespace deskcam {

// How far the content is from each edge of the window, in pixels.
struct Insets {
    uint32_t left = 0;
    uint32_t top = 0;
    uint32_t right = 0;
    uint32_t bottom = 0;
    bool operator==(const Insets&) const = default;
};

// A window as it is on the desktop now: its visible size and where its content is.
struct WindowShape {
    Size size;
    Insets insets;
    uint32_t dpi = 96;
    bool operator==(const WindowShape&) const = default;
};

// The content of a frame. Empty when the insets leave nothing.
Rect CropRect(Size frame, const Insets& insets);

// Chooses the insets for each captured frame. A frame and the desktop are never read at the
// same moment: while a window is resized or maximised, the newest frame may still show the
// shape before. Insets are distances from the edges, so they hold through a plain resize.
// While in doubt it leaves out a few lines of content rather than show a strip of title bar.
class FrameCropper {
public:
    // `now` is empty while the window cannot be measured (it is minimised or between two states).
    // `steady` is false from a change of the window until a frame that surely shows it.
    Insets For(Size frame, const std::optional<WindowShape>& now, bool steady, uint64_t ms);

private:
    void Remember(const WindowShape& shape);
    Insets Largest(Insets all) const;

    std::vector<WindowShape> matched_;   // The last shapes that frames had, newest first, one for each insets.
    Size otherFrame_, otherWindow_;      // A frame that does not have the window's size,
    uint64_t otherSince_ = 0;            // and since when that pair stands still.
};

}
