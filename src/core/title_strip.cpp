#include "core/title_strip.h"

#include <windows.h>

#include <algorithm>
#include <vector>

namespace deskcam {

namespace {
// In 96-dpi pixels.
constexpr uint32_t kTallest = 72;    // Dragged by more than this, a window is dragged by its content.
constexpr uint32_t kResizeEdge = 12; // The top edge may resize the window before the title bar begins.
constexpr uint32_t kStep = 4;

bool IsTitlePart(intptr_t code)
{
    switch (code) {
    case HTCAPTION: case HTSYSMENU: case HTMINBUTTON: case HTMAXBUTTON: case HTCLOSE: case HTHELP: return true;
    default: return false;
    }
}
}

std::optional<uint32_t> TitleStripHeight(Size content, uint32_t dpi, const HitTest& hit)
{
    const auto px = [&](uint32_t v) { return v * dpi / 96; };
    const uint32_t step = std::max(px(kStep), 1u);

    // Tabs, a menu or a search box are not title parts, so ask across the whole width, and
    // closer together beside the caption buttons, where a full tab strip still has a gap.
    std::vector<uint32_t> columns;
    for (uint32_t i = 1; i < 16; ++i) columns.push_back(uint32_t(uint64_t(content.width) * i / 16));
    for (uint32_t v : { 12, 60, 110, 145, 155, 170, 190, 215 })
        if (px(v) < content.width) columns.push_back(content.width - px(v));
    if (px(12) < content.width) columns.push_back(px(12));

    uint32_t strip = 0;
    for (const uint32_t x : columns) {
        bool silent = false;
        const auto title = [&](uint32_t y) {
            const auto code = hit(x, y);
            if (!code) silent = true;
            return code && IsTitlePart(*code);
        };

        uint32_t in = 0;
        const uint32_t lastStart = std::min(px(kResizeEdge), content.height ? content.height - 1 : 0);
        while (in <= lastStart && !title(in)) {
            if (silent) return std::nullopt;
            in += step;
        }
        if (in > lastStart) continue;

        const uint32_t limit = std::min(px(kTallest) + 1, content.height);
        uint32_t out = in + step;
        while (out < limit && title(out)) {
            in = out;
            out += step;
        }
        if (silent) return std::nullopt;
        if (out >= limit) continue; // Never ended: this says nothing about a title bar.
        while (out - in > 1) {
            const uint32_t middle = (in + out) / 2;
            (title(middle) ? in : out) = middle;
        }
        if (silent) return std::nullopt;
        strip = std::max(strip, out);
    }
    return strip ? std::optional(strip) : std::nullopt;
}

}
