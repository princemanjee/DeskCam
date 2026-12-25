#include "app/picker.h"

#include "app/camera_capture.h"
#include "app/ids.h"
#include "app/instance.h"

#include <windowsx.h>

#include <algorithm>
#include <memory>
#include <vector>

namespace deskcam {

namespace {
constexpr UINT_PTR kTimer = 1;
constexpr UINT kPreviewMs = 66;
// Posted, never called directly: a screen reader selects by sending messages from its
// own process, and COM (so capture too) refuses to work while such a message is handled.
constexpr UINT kStartPreview = WM_APP + 1;

// Layout in 96-dpi pixels.
constexpr int kMargin = 12, kListWidth = 320, kPreviewWidth = 480, kPreviewHeight = 270, kButtonHeight = 30, kButtonWidth = 140;
constexpr int kWidth = kMargin * 3 + kListWidth + kPreviewWidth;
constexpr int kHeight = kMargin * 3 + kPreviewHeight + kButtonHeight;

struct Picker {
    HWND window = nullptr;
    HWND list = nullptr;
    HFONT font = nullptr;
    int dpi = 96;
    std::vector<Source> sources;
    std::function<void(Source)> chosen;
    const std::atomic<bool>* hideTitleBar = nullptr;
    const std::atomic<Size>* frame = nullptr;

    // The preview is made by the same code as the camera picture, so it shows the same bars.
    std::unique_ptr<Gpu> gpu;
    std::unique_ptr<SourceCapture> capture;
    std::unique_ptr<Renderer> renderer;
    std::vector<uint32_t> pixels; // Empty: words are shown.
    std::wstring words;           // Those on the screen.
    Size previewSize;

    int Px(int v) const { return MulDiv(v, dpi, 96); }
    RECT PreviewRect() const
    {
        const int x = Px(kMargin * 2 + kListWidth), y = Px(kMargin);
        return { x, y, x + int(previewSize.width), y + int(previewSize.height) };
    }
};
std::unique_ptr<Picker> g_picker;

// What the preview says when it has no picture.
std::wstring Words(const Picker& p)
{
    const int at = ListBox_GetCurSel(p.list);
    if (at < 0) return L"Choose a monitor, a window or a camera";
    const auto& camera = p.sources[at].camera;
    if (!camera) return L"No picture (is the window minimised?)";
    const auto problem = camera->Problem();
    return problem.empty() ? L"Starting the camera..." : problem;
}

void StopPreview(Picker& p)
{
    p.capture = nullptr;
    p.renderer = nullptr;
    p.gpu = nullptr;
    p.pixels.clear();
}

void StartPreview(Picker& p)
{
    p.capture = nullptr;
    p.pixels.clear();
    const int at = ListBox_GetCurSel(p.list);
    EnableWindow(GetDlgItem(p.window, IDC_USE), at >= 0);
    if (at >= 0) {
        try {
            if (!p.gpu) p.gpu = std::make_unique<Gpu>();
            if (!p.renderer) p.renderer = std::make_unique<Renderer>(*p.gpu, p.previewSize, DXGI_FORMAT_B8G8R8A8_UNORM);
            p.capture = StartCapture(*p.gpu, p.sources[at], *p.hideTitleBar, *p.frame);
        } catch (const winrt::hresult_error&) {
            StopPreview(p); // The preview stays empty; the source may still be chosen.
        }
    }
    const RECT r = p.PreviewRect();
    InvalidateRect(p.window, &r, FALSE);
}

void FillList(Picker& p, const std::optional<Source>& selected)
{
    int select = -1;
    SetWindowRedraw(p.list, FALSE);
    ListBox_ResetContent(p.list);
    for (auto& s : p.sources) {
        const int at = ListBox_AddString(p.list, s.label.c_str());
        if (selected && s.SameAs(*selected)) select = at;
    }
    ListBox_SetCurSel(p.list, select);
    SetWindowRedraw(p.list, TRUE);
    InvalidateRect(p.list, nullptr, TRUE);
}

// Windows open, close and change title while the picker is open.
void Refresh(Picker& p)
{
    if (!p.list) return;
    auto now = ListSources();
    const bool same = std::equal(now.begin(), now.end(), p.sources.begin(), p.sources.end(),
        [](const Source& a, const Source& b) { return a.SameAs(b) && a.label == b.label; });
    if (same) return;
    const int at = ListBox_GetCurSel(p.list);
    const auto selected = at >= 0 ? std::optional(p.sources[at]) : std::nullopt;
    p.sources = std::move(now);
    FillList(p, selected);
    if (at >= 0 && ListBox_GetCurSel(p.list) < 0) PostMessageW(p.window, kStartPreview, 0, 0); // It closed: clear the preview.
}

void UpdatePreview(Picker& p)
{
    if (!p.capture) return;
    try {
        p.capture->For(*p.frame);
        if (!p.capture->Poll() && (!p.pixels.empty() || p.words == Words(p))) return;
        const Rect part = p.capture->Picture();
        const int at = ListBox_GetCurSel(p.list);
        if (!p.capture->Texture() || (!part.width && at >= 0 && p.sources[at].camera)) p.pixels.clear(); // Say why.
        else p.pixels.assign(size_t(p.previewSize.width) * p.previewSize.height, 0);
        if (part.width) p.renderer->Render(p.capture->Texture(), part, [&](const D3D11_MAPPED_SUBRESOURCE& map) {
            for (uint32_t y = 0; y < p.previewSize.height; ++y)
                memcpy(&p.pixels[size_t(y) * p.previewSize.width],
                    static_cast<const uint8_t*>(map.pData) + size_t(y) * map.RowPitch, p.previewSize.width * 4);
        });
    } catch (const winrt::hresult_error&) {
        StopPreview(p);
    }
    const RECT r = p.PreviewRect();
    InvalidateRect(p.window, &r, FALSE);
}

void Paint(Picker& p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(p.window, &ps);
    RECT r = p.PreviewRect();
    if (p.pixels.empty()) {
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        SetTextColor(dc, RGB(170, 170, 170));
        SetBkMode(dc, TRANSPARENT);
        SelectObject(dc, p.font);
        p.words = Words(p);
        InflateRect(&r, -p.Px(kMargin * 2), 0);
        RECT text = r;
        const int height = DrawTextW(dc, p.words.c_str(), -1, &text, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
        r.top += (r.bottom - r.top - height) / 2;
        DrawTextW(dc, p.words.c_str(), -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    } else {
        BITMAPINFO info{};
        info.bmiHeader = { sizeof(BITMAPINFOHEADER), LONG(p.previewSize.width), -LONG(p.previewSize.height), 1, 32, BI_RGB };
        SetDIBitsToDevice(dc, r.left, r.top, p.previewSize.width, p.previewSize.height, 0, 0, 0,
            p.previewSize.height, p.pixels.data(), &info, DIB_RGB_COLORS);
    }
    EndPaint(p.window, &ps);
}

void Use(Picker& p)
{
    const int at = ListBox_GetCurSel(p.list);
    if (at < 0) return;
    auto source = p.sources[at];
    auto chosen = p.chosen;
    DestroyWindow(p.window);
    chosen(std::move(source));
}

LRESULT CALLBACK PickerProc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (!g_picker) return DefWindowProcW(window, message, wp, lp);
    Picker& p = *g_picker;
    switch (message) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_LIST && HIWORD(wp) == LBN_SELCHANGE) PostMessageW(window, kStartPreview, 0, 0);
        else if (LOWORD(wp) == IDC_USE || (LOWORD(wp) == IDC_LIST && HIWORD(wp) == LBN_DBLCLK)) Use(p);
        else if (LOWORD(wp) == IDCANCEL) DestroyWindow(window);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE) {
            Refresh(p);
            SetFocus(p.list);
        }
        return 0;
    case kStartPreview:
        StartPreview(p);
        return 0;
    case WM_TIMER:
        UpdatePreview(p);
        return 0;
    case WM_PAINT:
        Paint(p);
        return 0;
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        KillTimer(window, kTimer);
        StopPreview(p);
        DeleteObject(p.font);
        g_picker = nullptr;
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

HWND Child(Picker& p, const wchar_t* type, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h)
{
    HWND child = CreateWindowExW(type == std::wstring(L"LISTBOX") ? WS_EX_CLIENTEDGE : 0, type, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
        p.Px(x), p.Px(y), p.Px(w), p.Px(h), p.window, reinterpret_cast<HMENU>(INT_PTR(id)), nullptr, nullptr);
    SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(p.font), TRUE);
    return child;
}
}

void OpenPicker(HINSTANCE instance, const std::optional<Source>& current,
    const std::atomic<bool>& hideTitleBar, const std::atomic<Size>& frame, std::function<void(Source)> chosen)
{
    if (g_picker) {
        SetForegroundWindow(g_picker->window);
        return;
    }
    static const ATOM registered = [&] {
        WNDCLASSEXW c{ sizeof(c) };
        c.lpfnWndProc = PickerProc;
        c.hInstance = instance;
        c.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_DESKCAM));
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        c.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        c.lpszClassName = g_instance->pickerClass;
        return RegisterClassExW(&c);
    }();
    if (!registered) return;

    auto sources = ListSources(); // Before the picker exists, so it is never in its own list.

    // Open on the monitor the person is working on.
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO monitor{ sizeof(monitor) };
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY), &monitor);

    constexpr DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    HWND window = CreateWindowExW(0, g_instance->pickerClass, L"DeskCam - choose a source", kStyle,
        monitor.rcWork.left, monitor.rcWork.top, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) return;

    g_picker = std::make_unique<Picker>();
    Picker& p = *g_picker;
    p.window = window;
    p.dpi = int(GetDpiForWindow(window));
    p.sources = std::move(sources);
    p.chosen = std::move(chosen);
    p.hideTitleBar = &hideTitleBar;
    p.frame = &frame;
    p.previewSize = { uint32_t(p.Px(kPreviewWidth)), uint32_t(p.Px(kPreviewHeight)) };

    NONCLIENTMETRICSW metrics{ sizeof(metrics) };
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, p.dpi);
    p.font = CreateFontIndirectW(&metrics.lfMessageFont);

    RECT r{ 0, 0, p.Px(kWidth), p.Px(kHeight) };
    AdjustWindowRectExForDpi(&r, kStyle, FALSE, 0, p.dpi);
    const int w = r.right - r.left, h = r.bottom - r.top;
    const RECT& work = monitor.rcWork;
    SetWindowPos(window, nullptr, work.left + (work.right - work.left - w) / 2, work.top + (work.bottom - work.top - h) / 2, w, h, SWP_NOZORDER);

    p.list = Child(p, L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL, IDC_LIST,
        kMargin, kMargin, kListWidth, kHeight - kMargin * 2);
    const int row = kHeight - kMargin - kButtonHeight;
    const int right = kWidth - kMargin;
    Child(p, L"BUTTON", L"Use this source", BS_DEFPUSHBUTTON, IDC_USE, right - kButtonWidth * 2 - 8, row, kButtonWidth, kButtonHeight);
    Child(p, L"BUTTON", L"Cancel", 0, IDCANCEL, right - kButtonWidth, row, kButtonWidth, kButtonHeight);

    FillList(p, current);
    StartPreview(p);
    SetTimer(window, kTimer, kPreviewMs, nullptr);
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    SetFocus(p.list);
}

bool RefreshPicker()
{
    if (!g_picker) return false;
    Refresh(*g_picker);
    return true;
}

void ClosePicker()
{
    if (g_picker) DestroyWindow(g_picker->window);
}

bool PickerMessage(MSG& message)
{
    if (!g_picker) return false;
    // Enter in the list means the default button.
    if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN && message.hwnd == g_picker->list) {
        Use(*g_picker);
        return true;
    }
    return IsDialogMessageW(g_picker->window, &message);
}

}
