// A busy window for `bun run measure` when Windows sends, like that of the Mac (mac/Tests/e2e/busy.swift): small text
// that scrolls up, a grainy picture that moves sideways, all of it somewhere else every 5 seconds, and the clock of
// this PC as squares in the top left corner. A calm one shows the same, but only the clock moves.
#pragma once
#include <windows.h>
#include <dwmapi.h>

#include "time_squares.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

namespace deskcam::testing {

// Microseconds since 1970.
inline int64_t WallClock()
{
    FILETIME t;
    GetSystemTimePreciseAsFileTime(&t);
    return (int64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10 - 11'644'473'600'000'000;
}

class BusyWindow {
public:
    static constexpr wchar_t kTitle[] = L"DeskCam test, busy";

    // Behind the other windows, at the bottom right of the main monitor. Never takes the focus. All of it has to be on
    // the monitor, because Windows draws nothing outside.
    BusyWindow(int width, bool calm) : width_(width), height_(width * 9 / 16), calm_(calm)
    {
        thread_ = std::jthread([this](std::stop_token stop) { Run(stop); });
        while (!ready_) Sleep(10);
        if (!window_) throw std::runtime_error("the busy window did not open");
    }

private:
    struct Image {
        Image(int w, int h) : dc(CreateCompatibleDC(nullptr)), width(w), height(h)
        {
            BITMAPINFO info{};
            info.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
            void* bits = nullptr;
            bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            pixels = static_cast<uint32_t*>(bits);
            before = SelectObject(dc, bitmap);
        }
        ~Image()
        {
            SelectObject(dc, before);
            DeleteObject(bitmap);
            DeleteDC(dc);
        }
        Image(const Image&) = delete;
        Image& operator=(const Image&) = delete;

        HDC dc;
        HBITMAP bitmap;
        HGDIOBJ before;
        uint32_t* pixels;
        int width, height;
    };

    static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
    {
        if (m == WM_GETMINMAXINFO) { // It may be larger than the monitor.
            reinterpret_cast<MINMAXINFO*>(lp)->ptMaxTrackSize = { 8000, 8000 };
            return 0;
        }
        if (m == WM_ERASEBKGND) return 1;
        return DefWindowProcW(w, m, wp, lp);
    }

    void Run(std::stop_token stop)
    {
        WNDCLASSW c{};
        c.lpfnWndProc = Proc;
        c.lpszClassName = L"DeskCamBusy";
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&c);
        RECT box{ 0, 0, width_, height_ };
        AdjustWindowRectEx(&box, WS_OVERLAPPEDWINDOW, FALSE, 0);
        RECT desk;
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &desk, 0);
        const int wide = box.right - box.left, high = box.bottom - box.top;
        const HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_APPWINDOW, c.lpszClassName, kTitle, WS_OVERLAPPEDWINDOW,
            std::max<int>(desk.left, desk.right - wide), std::max<int>(desk.top, desk.bottom - high), wide, high,
            nullptr, nullptr, nullptr, nullptr);
        if (window) {
            SetWindowPos(window, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            ShowWindow(window, SW_SHOWNOACTIVATE);
        }
        window_ = window;
        const int left = width_ * 62 / 100;
        Image all(width_, height_), words(left, height_), cloth(width_ - left, height_);
        DrawWords(words);
        DrawCloth(cloth);
        ready_ = true;
        while (window && !stop.stop_requested()) {
            for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
            Draw(window, all, words, cloth);
            DwmFlush(); // The next picture of the monitor.
        }
        if (window) DestroyWindow(window);
    }

    void Draw(HWND window, Image& all, const Image& words, const Image& cloth) const
    {
        const double time = calm_ ? 0 : double(GetTickCount64()) / 1000, now = time + std::floor(time / 5) * 1.7;
        const int up = int(std::fmod(now * 180, height_)), aside = int(std::fmod(now * 120, cloth.width));
        BitBlt(all.dc, words.width - aside, 0, cloth.width, height_, cloth.dc, 0, 0, SRCCOPY);
        BitBlt(all.dc, words.width - aside + cloth.width, 0, cloth.width, height_, cloth.dc, 0, 0, SRCCOPY);
        BitBlt(all.dc, 0, -up, words.width, height_, words.dc, 0, 0, SRCCOPY); // The cloth reached over it.
        BitBlt(all.dc, 0, height_ - up, words.width, height_, words.dc, 0, 0, SRCCOPY);
        const int cell = width_ / kSquaresInARow;
        const uint64_t code = SquaresOf(uint64_t(WallClock() / 1000));
        for (int i = 0; i < kSquares; ++i) {
            const RECT square{ i * cell, 0, (i + 1) * cell, cell };
            FillRect(all.dc, &square, static_cast<HBRUSH>(GetStockObject(code >> (kSquares - 1 - i) & 1 ? WHITE_BRUSH : BLACK_BRUSH)));
        }
        const HDC dc = GetDC(window);
        BitBlt(dc, 0, 0, width_, height_, all.dc, 0, 0, SRCCOPY);
        ReleaseDC(window, dc);
        GdiFlush();
    }

    // Small coloured text, as in an editor.
    static void DrawWords(Image& image)
    {
        const wchar_t* some[] = { L"let", L"frame", L"if", L"return", L"decoder", L"=", L"size.width", L"+", L"func", L"0x47653", L"queue",
            L"{", L"}", L"await", L"// why", L"\"text\"", L"guard", L"->", L"picture", L"[i]" };
        const COLORREF colours[] = { RGB(255, 255, 255), RGB(90, 200, 220), RGB(255, 90, 130), RGB(255, 214, 10), RGB(60, 210, 90), RGB(170, 170, 170) };
        std::mt19937 random(1);
        const RECT box{ 0, 0, image.width, image.height };
        const HBRUSH paper = CreateSolidBrush(RGB(28, 31, 38));
        FillRect(image.dc, &box, paper);
        DeleteObject(paper);
        const HFONT font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
        const HGDIOBJ before = SelectObject(image.dc, font);
        SetBkMode(image.dc, TRANSPARENT);
        for (int y = 0; y < image.height - 15; y += 16)
            for (int x = 8 + 24 * int(random() % 5); x < image.width;) {
                const std::wstring word = std::wstring(some[random() % std::size(some)]) + L" ";
                SetTextColor(image.dc, colours[random() % std::size(colours)]);
                TextOutW(image.dc, x, y, word.c_str(), int(word.size()));
                SIZE size;
                GetTextExtentPoint32W(image.dc, word.c_str(), int(word.size()), &size);
                x += size.cx;
            }
        SelectObject(image.dc, before);
        DeleteObject(font);
        GdiFlush();
    }

    // Soft colours with fine grain over them, as in a photo.
    static void DrawCloth(Image& image)
    {
        std::mt19937 random(2);
        std::uniform_real_distribution<double> grain(-14, 14);
        constexpr double kTurn = 6.283185307179586;
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x) {
                const double a = double(x) / image.width * kTurn, b = double(y) / image.height * kTurn, g = grain(random);
                uint32_t pixel = 0;
                for (int i = 0; i < 3; ++i) {
                    const double phase = i * 2.1;
                    const double v = 128 + 60 * std::sin(3 * a + phase + 2 * std::sin(2 * b)) + 30 * std::sin(11 * a + 7 * b + phase) + g;
                    pixel |= uint32_t(v < 0 ? 0 : v > 255 ? 255 : v) << (8 * i);
                }
                image.pixels[size_t(y) * image.width + x] = pixel;
            }
    }

    const int width_, height_;
    const bool calm_;
    std::atomic<HWND> window_ = nullptr;
    std::atomic<bool> ready_ = false;
    std::jthread thread_; // Last: it uses all of the above.
};

}
