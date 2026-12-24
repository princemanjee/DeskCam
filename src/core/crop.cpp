#include "core/crop.h"

#include <algorithm>

namespace deskcam {

namespace {
constexpr uint64_t kSettledMs = 300;
constexpr size_t kRemembered = 4;

uint32_t ScaleUp(uint32_t v, uint32_t to, uint32_t from)
{
    return from ? uint32_t((uint64_t(v) * to + from - 1) / from) : v;
}
}

Rect CropRect(Size frame, const Insets& in)
{
    if (uint64_t(in.left) + in.right >= frame.width || uint64_t(in.top) + in.bottom >= frame.height) return {};
    return { in.left, in.top, frame.width - in.left - in.right, frame.height - in.top - in.bottom };
}

void FrameCropper::Remember(const WindowShape& shape)
{
    std::erase_if(matched_, [&](const WindowShape& s) { return s.insets == shape.insets; });
    matched_.insert(matched_.begin(), shape);
    if (matched_.size() > kRemembered) matched_.pop_back();
}

Insets FrameCropper::Largest(Insets all) const
{
    for (const auto& s : matched_)
        all = { std::max(all.left, s.insets.left), std::max(all.top, s.insets.top),
                std::max(all.right, s.insets.right), std::max(all.bottom, s.insets.bottom) };
    return all;
}

Insets FrameCropper::For(Size frame, const std::optional<WindowShape>& now, bool steady, uint64_t ms)
{
    if (now && frame == now->size) {
        Remember(*now);
        otherSince_ = 0;
        if (!steady) return Largest(now->insets); // The new size, perhaps still drawn in the old way.
        std::erase_if(matched_, [&](const WindowShape& s) { return s.dpi != now->dpi; });
        return now->insets;
    }

    if (now && (!otherSince_ || otherFrame_ != frame || otherWindow_ != now->size)) {
        otherFrame_ = frame;
        otherWindow_ = now->size;
        otherSince_ = ms;
    }
    if (now && ms - otherSince_ >= kSettledMs) {
        // Not a resize under way: Windows draws this window at another scale than it is captured.
        const auto& i = now->insets;
        const Size w = now->size;
        return { ScaleUp(i.left, frame.width, w.width), ScaleUp(i.top, frame.height, w.height),
                 ScaleUp(i.right, frame.width, w.width), ScaleUp(i.bottom, frame.height, w.height) };
    }
    if (matched_.empty() && !now) return { 0, UINT32_MAX, 0, 0 }; // Never measured: show nothing.
    if (steady && !matched_.empty() && matched_.front().size == frame) return matched_.front().insets; // Minimised.
    return Largest(now ? now->insets : Insets{});
}

}
