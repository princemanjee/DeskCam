// Captures real windows with the same code as the camera and the preview, and looks at every
// edge of the picture. Needs no setup and no camera, and leaves a running DeskCam alone.
// Opens coloured windows for some seconds, on every monitor.
//   capture_tests [part of a test's name]      the tests
//   capture_tests <part of a title> <file.bmp> what the camera would show of that window
#include "app/capture.h"
#include "check.h"

#include <dwmapi.h>

#include <cstdlib>
#include <fstream>
#include <functional>
#include <thread>

using namespace deskcam;

namespace {
// The content is green with a yellow line around it, so both a strip too much and a line
// too little are seen. A title bar that the window draws itself is red.
constexpr COLORREF kGreen = RGB(0, 200, 0), kYellow = RGB(250, 250, 0), kRed = RGB(230, 0, 0);

struct Style {
    int ownStrip = 0;    // Height of a title bar in the content.
    bool tellsStrip = true; // Whether WM_NCHITTEST names it.
    DWORD window = WS_OVERLAPPEDWINDOW;
};

class TestWindow {
public:
    explicit TestWindow(Style style, RECT at = { 200, 200, 1000, 800 }) : style_(style)
    {
        thread_ = std::thread([this, at] {
            WNDCLASSW c{};
            c.lpfnWndProc = Proc;
            c.lpszClassName = L"DeskCamCaptureTest";
            c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            c.hbrBackground = CreateSolidBrush(kGreen);
            RegisterClassW(&c);
            HWND w = CreateWindowExW(WS_EX_TOPMOST, c.lpszClassName, L"DeskCam capture test", style_.window,
                at.left, at.top, at.right - at.left, at.bottom - at.top, nullptr, nullptr, nullptr, this);
            SetWindowPos(w, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            ShowWindow(w, SW_SHOWNOACTIVATE);
            window_ = w;
            MSG m;
            while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
        });
        while (!window_) Sleep(5);
    }
    ~TestWindow()
    {
        PostMessageW(window_, WM_CLOSE, 0, 0);
        thread_.join();
    }
    HWND Window() const { return window_; }
    Source AsSource() const { return { nullptr, window_, L"" }; }
    void Move(int x, int y, int w, int h) { SetWindowPos(window_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE); }

    // The content below its own title bar.
    Size Content() const
    {
        RECT r;
        GetClientRect(window_, &r);
        return { uint32_t(r.right), uint32_t(r.bottom - style_.ownStrip) };
    }

    std::atomic<int> tallCaption = 0; // A caption of this height instead of the normal one.

private:
    static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
    {
        if (m == WM_NCCREATE)
            SetWindowLongPtrW(w, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        auto self = reinterpret_cast<TestWindow*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (!self) return DefWindowProcW(w, m, wp, lp);
        const Style& style = self->style_;
        switch (m) {
        case WM_NCCALCSIZE:
            if (wp && (style.ownStrip || self->tallCaption)) {
                RECT& r = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0];
                const LONG top = r.top;
                DefWindowProcW(w, m, wp, lp);
                if (self->tallCaption) r.top = top + self->tallCaption;
                else r.top = top + (IsZoomed(w) ? GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER) : 0);
                return 0;
            }
            break;
        case WM_NCHITTEST:
            if (style.ownStrip) {
                POINT p{ short(LOWORD(lp)), short(HIWORD(lp)) };
                ScreenToClient(w, &p);
                return style.tellsStrip && p.y < style.ownStrip ? HTCAPTION : HTCLIENT;
            }
            break;
        case WM_SIZE: InvalidateRect(w, nullptr, FALSE); break;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            const auto fill = [&](RECT q, COLORREF c) {
                HBRUSH b = CreateSolidBrush(c);
                FillRect(dc, &q, b);
                DeleteObject(b);
            };
            fill({ 0, 0, r.right, style.ownStrip }, kRed);
            r.top = style.ownStrip;
            fill(r, kYellow);
            InflateRect(&r, -1, -1);
            fill(r, kGreen);
            EndPaint(w, &ps);
            return 0;
        }
        case WM_DESTROY: PostQuitMessage(0); break;
        }
        return DefWindowProcW(w, m, wp, lp);
    }

    const Style style_;
    std::atomic<HWND> window_ = nullptr;
    std::thread thread_;
};

bool Near(COLORREF a, COLORREF b)
{
    auto close = [](int x, int y) { return std::abs(x - y) <= 40; };
    return close(GetRValue(a), GetRValue(b)) && close(GetGValue(a), GetGValue(b)) && close(GetBValue(a), GetBValue(b));
}

// What the camera would show, at the size of the picture itself.
class Eye {
public:
    explicit Eye(const Source& source) : capture_(gpu_, source, hide) {}

    bool Look()
    {
        if (!capture_.Poll()) return false;
        Draw();
        return true;
    }
    void Draw()
    {
        const Rect p = capture_.Picture();
        // One pixel for one pixel: an odd size loses its last line.
        const Size even{ p.width & ~1u, p.height & ~1u };
        Draw({ p.x, p.y, even.width, even.height }, { std::max(even.width, 2u), std::max(even.height, 2u) });
    }
    void Draw(Rect part, Size frame)
    {
        size = frame;
        pixels.assign(size_t(size.width) * size.height, 0);
        if (!part.width || !part.height) return;
        Renderer renderer(gpu_, size, DXGI_FORMAT_B8G8R8A8_UNORM);
        renderer.Render(capture_.Texture(), part, [&](const D3D11_MAPPED_SUBRESOURCE& map) {
            pixels.resize(size_t(size.width) * size.height);
            for (uint32_t y = 0; y < size.height; ++y)
                memcpy(&pixels[size_t(y) * size.width], static_cast<const uint8_t*>(map.pData) + size_t(y) * map.RowPitch, size.width * 4);
        });
    }
    bool Until(const std::function<bool()>& ready, uint64_t ms = 3000)
    {
        for (const auto end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(10)) {
            Look();
            if (capture_.Texture() && ready()) return true;
        }
        const Rect p = capture_.Picture();
        std::printf("      picture %u,%u %ux%u\n", p.x, p.y, p.width, p.height);
        if (!pixels.empty()) Save(L"failed.bmp");
        return false;
    }
    void Settle(uint64_t ms = 500)
    {
        for (const auto end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(10)) Look();
    }

    COLORREF At(uint32_t x, uint32_t y) const
    {
        const uint32_t c = pixels[size_t(y) * size.width + x];
        return RGB(BYTE(c >> 16), BYTE(c >> 8), BYTE(c));
    }

    // The content to its last line, and nothing around it. Windows rounds the corners.
    bool IsExactly(Size content) const
    {
        const Rect p = capture_.Picture();
        if (p.width != content.width || p.height != content.height) return false;
        if (pixels.empty() || size.width != (p.width & ~1u) || size.height != (p.height & ~1u)) return false;
        const uint32_t w = size.width, h = size.height, corner = 16;
        for (uint32_t x = corner; x < w - corner; ++x)
            if (!Near(At(x, 0), kYellow) || !Near(At(x, 2), kGreen) || !Near(At(x, h - 3), kGreen)) return false;
        for (uint32_t y = corner; y < h - corner; ++y)
            if (!Near(At(0, y), kYellow) || !Near(At(2, y), kGreen) || !Near(At(w - 3, y), kGreen)) return false;
        return Near(At(w / 2, h - 1), content.height % 2 ? kGreen : kYellow)
            && Near(At(w - 1, h / 2), content.width % 2 ? kGreen : kYellow);
    }

    Rect Picture() const { return capture_.Picture(); }

    void Save(const std::wstring& file) const
    {
        BITMAPINFOHEADER info{ sizeof(info), LONG(size.width), -LONG(size.height), 1, 32, BI_RGB };
        BITMAPFILEHEADER head{ 0x4D42, DWORD(sizeof(head) + sizeof(info) + pixels.size() * 4), 0, 0, sizeof(head) + sizeof(info) };
        std::ofstream(file.c_str(), std::ios::binary).write(reinterpret_cast<char*>(&head), sizeof(head))
            .write(reinterpret_cast<char*>(&info), sizeof(info)).write(reinterpret_cast<const char*>(pixels.data()), pixels.size() * 4);
    }

    std::atomic<bool> hide = true;
    Size size;
    std::vector<uint32_t> pixels;

private:
    Gpu gpu_;
    Capture capture_;
};

Size VisibleSize(HWND window)
{
    RECT r{};
    DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r));
    return { uint32_t(r.right - r.left), uint32_t(r.bottom - r.top) };
}

std::vector<RECT> Monitors()
{
    std::vector<RECT> all;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
        MONITORINFO info{ sizeof(info) };
        GetMonitorInfoW(m, &info);
        reinterpret_cast<std::vector<RECT>*>(p)->push_back(info.rcWork);
        return TRUE;
    }, LPARAM(&all));
    return all;
}

// Every state a person can put a window in.
void CheckAllStates(Style style)
{
    TestWindow w(style);
    Eye eye(w.AsSource());
    const auto exact = [&] { return eye.IsExactly(w.Content()); };
    CHECK(eye.Until(exact));

    w.Move(200, 200, 1101, 653);
    CHECK(eye.Until(exact));
    w.Move(200, 200, 500, 400);
    CHECK(eye.Until(exact));

    for (const RECT& m : Monitors()) {
        w.Move(m.left + 60, m.top + 60, 700, 500);
        CHECK(eye.Until(exact));
        ShowWindow(w.Window(), SW_MAXIMIZE);
        CHECK(eye.Until([&] { return IsZoomed(w.Window()) && exact(); }));
        eye.Settle();
        CHECK(exact());
        ShowWindow(w.Window(), SW_SHOWNOACTIVATE);
        CHECK(eye.Until([&] { return !IsZoomed(w.Window()) && exact(); }));
    }

    ShowWindow(w.Window(), SW_SHOWMINNOACTIVE);
    eye.Settle();
    CHECK(eye.At(eye.size.width / 2, 0) == eye.At(eye.size.width / 4, 0)); // Still the last picture.
    CHECK(Near(eye.At(eye.size.width / 2, 0), kYellow));
    ShowWindow(w.Window(), SW_SHOWNOACTIVATE);
    CHECK(eye.Until(exact));
}
}

TEST(ordinary_window_shows_its_content_only) { CheckAllStates({}); }

TEST(window_with_its_own_title_bar_shows_what_is_below_it) { CheckAllStates({ .ownStrip = 41 }); }

TEST(title_bar_does_not_bleed_in_when_the_picture_is_scaled)
{
    TestWindow w({ .ownStrip = 41 });
    Eye eye(w.AsSource());
    CHECK(eye.Until([&] { return eye.IsExactly(w.Content()); }));
    const Rect p = eye.Picture();
    for (const Size frame : { Size{ 1920, 1080 }, Size{ 1280, 720 }, Size{ 480, 270 } }) {
        eye.Draw(p, frame);
        const Rect fit = FitRect({ p.width, p.height }, frame);
        for (uint32_t x = fit.x + 40; x < fit.x + fit.width - 40; ++x) {
            const COLORREF c = eye.At(x, fit.y); // Yellow and green, in any mix: never more red than green.
            CHECK(GetGValue(c) >= 180 && GetRValue(c) <= 255 && GetBValue(c) <= 40);
        }
    }
}

TEST(own_title_bar_that_the_window_does_not_tell_is_cut_at_the_caption_buttons)
{
    TestWindow w({ .ownStrip = 60, .tellsStrip = false });
    Eye eye(w.AsSource());
    RECT buttons{};
    DwmGetWindowAttribute(w.Window(), DWMWA_CAPTION_BUTTON_BOUNDS, &buttons, sizeof(buttons));
    const uint32_t height = uint32_t(buttons.bottom - buttons.top);
    CHECK(height > 0);
    CHECK(eye.Until([&] { return eye.Picture().y == height; }));
}

TEST(window_without_a_title_bar_is_whole)
{
    TestWindow w({ .window = WS_POPUP });
    Eye eye(w.AsSource());
    CHECK(eye.Until([&] { return eye.Picture() == Rect{ 0, 0, 800, 600 } && eye.IsExactly(w.Content()); }));
}

TEST(window_that_is_only_a_title_bar_is_black)
{
    TestWindow w({});
    Eye eye(w.AsSource());
    CHECK(eye.Until([&] { return eye.IsExactly(w.Content()); }));
    w.Move(200, 200, 400, 10);
    CHECK(eye.Until([&] { return eye.Picture() == Rect{} && eye.At(0, 0) == RGB(0, 0, 0) && eye.At(1, 1) == RGB(0, 0, 0); }));
    w.Move(200, 200, 800, 600);
    CHECK(eye.Until([&] { return eye.IsExactly(w.Content()); }));
}

TEST(title_bar_comes_back_and_goes_without_a_new_frame)
{
    TestWindow w({});
    RECT before, after;
    GetWindowRect(w.Window(), &before);
    Eye eye(w.AsSource());
    CHECK(eye.Until([&] { return eye.IsExactly(w.Content()); }));
    eye.Settle(); // The window is still now.
    eye.hide = false;
    const Size whole = VisibleSize(w.Window());
    CHECK(eye.Until([&] { return eye.Picture() == Rect{ 0, 0, whole.width, whole.height }; }));
    eye.hide = true;
    CHECK(eye.Until([&] { return eye.IsExactly(w.Content()); }));
    GetWindowRect(w.Window(), &after);
    CHECK(EqualRect(&before, &after));
}

// A move to a monitor with another scale changes the caption height and the size at once.
TEST(another_caption_height_is_followed)
{
    TestWindow w({});
    Eye eye(w.AsSource());
    const auto exact = [&] { return eye.IsExactly(w.Content()); };
    CHECK(eye.Until(exact));
    for (const int percent : { 125, 150, 200, 100 }) {
        w.tallCaption = 31 * percent / 100;
        SetWindowPos(w.Window(), nullptr, 220, 220, 800 * percent / 100, 600 * percent / 100, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        CHECK(eye.Until(exact));
        eye.Settle();
        CHECK(exact());
    }
}

TEST(no_strip_is_seen_while_the_window_is_resized_and_moved)
{
    for (const Style style : { Style{}, Style{ .ownStrip = 41 } }) {
        TestWindow w(style);
        Eye eye(w.AsSource());
        CHECK(eye.Until([&] { return eye.IsExactly(w.Content()); }));
        std::atomic<bool> stop = false;
        std::thread hand([&] {
            for (int i = 0; i < 240 && !stop; ++i) {
                const int d = std::abs(i % 80 - 40) * 10;
                w.Move(200 + i, 200 + d / 2, 600 + d, 450 + d / 2);
                Sleep(12);
            }
            ShowWindow(w.Window(), SW_MAXIMIZE);
            Sleep(400);
            ShowWindow(w.Window(), SW_SHOWNOACTIVATE);
            Sleep(400);
            stop = true;
        });
        int frames = 0, strips = 0;
        while (!stop) {
            if (eye.Look()) {
                ++frames;
                // In the top line only the content's own colours may be seen.
                const COLORREF c = eye.At(eye.size.width / 2, 0);
                if (!Near(c, kYellow) && !Near(c, kGreen)) {
                    if (!strips++) {
                        std::printf("      strip of %06X, picture %u,%u %ux%u\n", unsigned(c),
                            eye.Picture().x, eye.Picture().y, eye.Picture().width, eye.Picture().height);
                        eye.Save(L"strip.bmp");
                    }
                }
            }
            Sleep(5);
        }
        hand.join();
        std::printf("      %d frames, %d with a strip\n", frames, strips);
        CHECK(frames > 60);
        CHECK_EQ(strips, 0);
        CHECK(eye.Until([&] { return eye.IsExactly(w.Content()); }));
    }
}

TEST(monitors_are_never_cropped)
{
    for (const Source& s : ListSources()) {
        if (!s.monitor) continue;
        MONITORINFO info{ sizeof(info) };
        GetMonitorInfoW(s.monitor, &info);
        const Rect whole{ 0, 0, uint32_t(info.rcMonitor.right - info.rcMonitor.left), uint32_t(info.rcMonitor.bottom - info.rcMonitor.top) };
        Eye eye(s);
        CHECK(eye.Until([&] { return eye.Picture() == whole; }));
    }
}

int wmain(int count, wchar_t** words)
{
    winrt::init_apartment();
    if (count == 3) {
        for (const Source& s : ListSources()) {
            if (!s.window || s.label.find(words[1]) == std::wstring::npos) continue;
            Eye eye(s);
            eye.Settle(1000);
            const Rect p = eye.Picture();
            const Size whole = VisibleSize(s.window);
            std::printf("window %ux%u, picture %u,%u %ux%u\n", whole.width, whole.height, p.x, p.y, p.width, p.height);
            if (!eye.pixels.empty()) eye.Save(words[2]);
            return 0;
        }
        std::printf("no such window\n");
        return 1;
    }
    return check::RunAll(count == 2 ? winrt::to_string(words[1]) : "");
}
