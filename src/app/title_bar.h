// Finds a window's content on the desktop, without its title bar and frame.
#pragma once
#include "core/crop.h"

#include <windows.h>

#include <optional>
#include <vector>

namespace deskcam {

class WindowMeasure {
public:
    explicit WindowMeasure(HWND window) : window_(window) {}

    HWND Window() const { return window_; }
    // Empty while the window is minimised, between two states, or gone.
    std::optional<WindowShape> Now();

private:
    // Everything but the size that the frame and title bar depend on.
    struct Look {
        Insets client; // From the edges of the window, with its invisible border.
        UINT dpi = 0;
        LONG_PTR style = 0;
        bool operator==(const Look&) const = default;
    };
    std::optional<Insets> Border(const Look& look, const RECT& window);
    uint32_t Strip(const Look& look, POINT origin, Size client);

    const HWND window_;

    // The invisible border of each look. Windows reports the visible frame some time after
    // the window itself has moved, so it is only believed when both stand still.
    struct KnownBorder {
        Look look;
        Insets border;
    };
    std::vector<KnownBorder> borders_;
    RECT seenWindow_{}, seenFrame_{};
    Look seenLook_;
    uint64_t seenSince_ = 0;

    // The title bar that the window draws itself.
    Look look_;
    uint32_t strip_ = 0;
    uint64_t askedAt_ = 0; // When the window was last asked for its title bar; 0 if never.
};

}
