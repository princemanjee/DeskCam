#include "app/title_bar.h"

#include "core/title_strip.h"

#include <dwmapi.h>

#include <algorithm>

namespace deskcam {

namespace {
constexpr uint64_t kAskAgainMs = 1000; // An app may show or hide its own title bar at any time.
constexpr UINT kAnswerMs = 50;
constexpr uint64_t kSteadyMs = 60;         // The visible frame is this far behind at most.
constexpr uint64_t kSteadyAnywayMs = 500;  // After this even an unlikely border is taken as it is.
constexpr LONG kWidestBorder = 24;         // In 96-dpi pixels.

uint32_t Distance(LONG v) { return uint32_t(std::max(v, 0L)); }

// Windows asks the window under the point first, and the one below it if that is transparent.
std::optional<intptr_t> AskWindow(HWND top, POINT screen)
{
    HWND target = top;
    for (;;) {
        POINT p = screen;
        ScreenToClient(target, &p);
        HWND child = ChildWindowFromPointEx(target, p, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
        if (!child || child == target) break;
        target = child;
    }
    for (;;) {
        DWORD_PTR code = 0;
        // SMTO_BLOCK: no message may reach the picker while it is busy here.
        if (!SendMessageTimeoutW(target, WM_NCHITTEST, 0, MAKELPARAM(screen.x, screen.y),
                SMTO_ABORTIFHUNG | SMTO_BLOCK, kAnswerMs, &code))
            return std::nullopt; // Busy, or run by an administrator.
        const auto answer = intptr_t(LRESULT(code));
        if (int(answer) != HTTRANSPARENT || target == top) return answer;
        target = GetAncestor(target, GA_PARENT);
        if (!target) return std::nullopt;
    }
}

uint32_t CaptionButtonHeight(HWND window)
{
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_CAPTION_BUTTON_BOUNDS, &r, sizeof(r)))) return 0;
    return uint32_t(std::max(r.bottom - r.top, 0L));
}

bool IsFullScreen(HWND window, POINT origin, Size client)
{
    MONITORINFO info{ sizeof(info) };
    if (IsZoomed(window) || !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info)) return false;
    const RECT& m = info.rcMonitor;
    return origin.x <= m.left && origin.y <= m.top
        && origin.x + LONG(client.width) >= m.right && origin.y + LONG(client.height) >= m.bottom;
}
}

std::optional<WindowShape> WindowMeasure::Now()
{
    WINDOWINFO info{ sizeof(info) }; // The window and its content at one moment.
    if (!GetWindowInfo(window_, &info) || (info.dwStyle & WS_MINIMIZE) || IsRectEmpty(&info.rcWindow)) return std::nullopt;
    const RECT &w = info.rcWindow, &c = info.rcClient;
    const Look look{ { Distance(c.left - w.left), Distance(c.top - w.top), Distance(w.right - c.right), Distance(w.bottom - c.bottom) },
                     GetDpiForWindow(window_), LONG_PTR(info.dwStyle) };
    const auto border = Border(look, w);
    if (!border) return std::nullopt;

    const auto inside = [](uint32_t client, uint32_t hidden) { return client > hidden ? client - hidden : 0; };
    WindowShape shape;
    shape.dpi = look.dpi;
    shape.size = { Distance(w.right - w.left - LONG(border->left + border->right)),
                   Distance(w.bottom - w.top - LONG(border->top + border->bottom)) };
    shape.insets = { inside(look.client.left, border->left), inside(look.client.top, border->top),
                     inside(look.client.right, border->right), inside(look.client.bottom, border->bottom) };

    const bool drawnByWindows = shape.insets.top * 2 >= uint32_t(GetSystemMetricsForDpi(SM_CYCAPTION, look.dpi));
    if (!drawnByWindows) shape.insets.top += Strip(look, { c.left, c.top }, { Distance(c.right - c.left), Distance(c.bottom - c.top) });
    return shape;
}

std::optional<Insets> WindowMeasure::Border(const Look& look, const RECT& w)
{
    const auto known = std::find_if(borders_.begin(), borders_.end(), [&](auto& k) { return k.look == look; });
    const auto fallback = known != borders_.end() ? std::optional(known->border) : std::nullopt;
    RECT f{};
    if (FAILED(DwmGetWindowAttribute(window_, DWMWA_EXTENDED_FRAME_BOUNDS, &f, sizeof(f)))) return fallback;

    const uint64_t now = GetTickCount64();
    if (!seenSince_ || !EqualRect(&w, &seenWindow_) || !EqualRect(&f, &seenFrame_) || look != seenLook_) {
        seenWindow_ = w;
        seenFrame_ = f;
        seenLook_ = look;
        seenSince_ = now;
    }
    const LONG widest = MulDiv(kWidestBorder, int(std::max(look.dpi, 96u)), 96);
    const auto likely = [&](LONG v) { return v >= 0 && v <= widest; };
    const bool plausible = likely(f.left - w.left) && likely(f.top - w.top) && likely(w.right - f.right) && likely(w.bottom - f.bottom);
    const Insets border{ Distance(f.left - w.left), Distance(f.top - w.top), Distance(w.right - f.right), Distance(w.bottom - f.bottom) };

    if (now - seenSince_ >= (plausible ? kSteadyMs : kSteadyAnywayMs)) {
        if (known != borders_.end()) {
            known->border = border;
        } else {
            if (borders_.size() >= 8) borders_.erase(borders_.begin());
            borders_.push_back({ look, border });
        }
        return border;
    }
    return fallback || !plausible ? fallback : std::optional(border);
}

// The title bar that the window draws in its own content.
uint32_t WindowMeasure::Strip(const Look& look, POINT origin, Size client)
{
    const uint64_t now = GetTickCount64();
    const bool sameLook = askedAt_ && look == look_;
    if (sameLook && now < askedAt_ + kAskAgainMs) return strip_;

    bool silent = false;
    const auto said = TitleStripHeight(client, look.dpi, [&](uint32_t x, uint32_t y) {
        const auto answer = AskWindow(window_, { origin.x + LONG(x), origin.y + LONG(y) });
        if (!answer) silent = true;
        return answer;
    });
    askedAt_ = std::max<uint64_t>(GetTickCount64(), 1);
    if (silent && sameLook) return strip_; // It is only busy.

    look_ = look;
    strip_ = said.value_or(0);
    // The buttons are a lower limit, and all there is when the window tells nothing.
    if ((look.style & WS_CAPTION) == WS_CAPTION && !IsFullScreen(window_, origin, client))
        strip_ = std::max(strip_, CaptionButtonHeight(window_));
    return strip_;
}

}
