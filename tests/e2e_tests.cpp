// Uses DeskCam as a person and a call app do: presses the real tray and picker
// controls, and reads the camera through the Windows camera service.
// Needs `DeskCam.exe --install` once. Opens a coloured window on the main monitor.
// It drives a test copy with its own camera, settings and window names, so a DeskCam
// that a person is using goes on undisturbed.
#include <unknwn.h>
#include <winrt/base.h>

#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <dwmapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <mfvirtualcamera.h>
#include <commctrl.h>
#include <shellapi.h>
#include <uiautomation.h>

#include "sender.h"

#include "app/ids.h"
#include "app/instance.h"
#include "check.h"
#include "core/camera_ids.h"
#include "core/frame_channel.h"
#include "core/geometry.h"

#include <array>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

using namespace deskcam;
using winrt::check_hresult;
using winrt::com_ptr;

namespace {
constexpr wchar_t kPatternTitle[] = L"DeskCam e2e pattern";
constexpr Size k720{ 1280, 720 };
constexpr Size k1080{ 1920, 1080 };
using Colours = std::array<COLORREF, 4>; // Top left, top right, bottom left, bottom right.
constexpr COLORREF kRed = RGB(230, 30, 30), kGreen = RGB(30, 200, 30), kBlue = RGB(30, 30, 230), kWhite = RGB(240, 240, 240);
constexpr COLORREF kBlack = RGB(0, 0, 0);

bool WaitFor(const std::function<bool()>& ready, DWORD ms = 10000)
{
    for (const auto end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(30))
        if (ready()) return true;
    return ready();
}

// A window with four coloured quarters, on its own thread.
class Pattern {
public:
    explicit Pattern(const wchar_t* title = kPatternTitle, POINT at = { 100, 100 })
    {
        const Colours normal{ kRed, kGreen, kBlue, kWhite }; // An earlier test may have painted others.
        for (int i = 0; i < 4; ++i) colours[i] = normal[i];
        thread_ = std::thread([this, title, at] {
            WNDCLASSW c{};
            c.lpfnWndProc = Proc;
            c.lpszClassName = L"DeskCamE2E";
            c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            RegisterClassW(&c);
            window_ = CreateWindowExW(WS_EX_TOPMOST, c.lpszClassName, title, WS_OVERLAPPEDWINDOW,
                at.x, at.y, 960, 540, nullptr, nullptr, nullptr, this);
            ShowWindow(window_, SW_SHOWNOACTIVATE);
            MSG m;
            while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
        });
        CHECK(WaitFor([&] { return window_ && IsWindowVisible(window_); }));
    }
    ~Pattern() { Close(); }

    void Close()
    {
        if (!thread_.joinable()) return;
        PostMessageW(window_, WM_CLOSE, 0, 0);
        thread_.join();
    }
    void Move(int x, int y, int w, int h) { SetWindowPos(window_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE); }
    void Paint(Colours c)
    {
        for (int i = 0; i < 4; ++i) colours[i] = c[i];
        InvalidateRect(window_, nullptr, FALSE);
    }
    HWND Window() const { return window_; }
    // A black bar runs from left to right, just above the middle, 60 steps a second.
    void Run(bool on)
    {
        if (on) SetTimer(window_, 1, 10, nullptr);
        else KillTimer(window_, 1);
        if (!on) bar_ = -1;
        InvalidateRect(window_, nullptr, FALSE);
    }

    // Middle of quarter i, on the desktop.
    POINT Middle(int i) const
    {
        RECT r;
        GetClientRect(window_, &r);
        POINT p{ r.right * (i % 2 ? 3 : 1) / 4, r.bottom * (i / 2 ? 3 : 1) / 4 };
        ClientToScreen(window_, &p);
        return p;
    }
    RECT Bounds() const
    {
        RECT r;
        DwmGetWindowAttribute(window_, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r));
        return r;
    }

    std::array<std::atomic<COLORREF>, 4> colours{ kRed, kGreen, kBlue, kWhite };

private:
    static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
    {
        if (m == WM_NCCREATE) SetWindowLongPtrW(w, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        const auto self = reinterpret_cast<Pattern*>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (m == WM_DESTROY) PostQuitMessage(0);
        if (m == WM_SIZE) InvalidateRect(w, nullptr, FALSE);
        if (m == WM_TIMER && self) {
            self->bar_ = (self->bar_ + 1) % 100;
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        if (m == WM_PAINT && self) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            const auto fill = [&](RECT q, COLORREF colour) {
                HBRUSH b = CreateSolidBrush(colour);
                FillRect(dc, &q, b);
                DeleteObject(b);
            };
            const RECT bar{ r.right * self->bar_ / 100, r.bottom * 40 / 100, r.right * (self->bar_ + 5) / 100, r.bottom * 48 / 100 };
            if (self->bar_ >= 0) { // First, and then not painted over: so it never flickers.
                fill(bar, kBlack);
                ExcludeClipRect(dc, bar.left, bar.top, bar.right, bar.bottom);
            }
            for (int i = 0; i < 4; ++i)
                fill({ i % 2 ? r.right / 2 : 0, i / 2 ? r.bottom / 2 : 0, i % 2 ? r.right : r.right / 2, i / 2 ? r.bottom : r.bottom / 2 }, self->colours[i]);
            EndPaint(w, &ps);
            return 0;
        }
        return DefWindowProcW(w, m, wp, lp);
    }

    std::atomic<int> bar_ = -1; // Percent of the width; -1: none.
    std::atomic<HWND> window_ = nullptr;
    std::thread thread_;
};

// The camera as any Media Foundation app sees it.
std::vector<com_ptr<IMFActivate>> DeskCams(const Instance& instance = kTestInstance)
{
    com_ptr<IMFAttributes> a;
    check_hresult(MFCreateAttributes(a.put(), 1));
    check_hresult(a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
    IMFActivate** list = nullptr;
    UINT32 count = 0;
    check_hresult(MFEnumDeviceSources(a.get(), &list, &count));
    std::vector<com_ptr<IMFActivate>> found;
    for (UINT32 i = 0; i < count; ++i) {
        com_ptr<IMFActivate> device;
        device.attach(list[i]);
        wchar_t name[256]{};
        device->GetString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, name, ARRAYSIZE(name), nullptr);
        if (std::wstring(name).starts_with(instance.cameraName)) found.push_back(device);
    }
    CoTaskMemFree(list);
    return found;
}

class Viewer {
public:
    explicit Viewer(const Instance& instance = kTestInstance)
    {
        CHECK(WaitFor([&] { return DeskCams(instance).size() == 1; }));
        device_ = DeskCams(instance).at(0);
        check_hresult(device_->ActivateObject(IID_PPV_ARGS(source_.put())));
        check_hresult(MFCreateSourceReaderFromMediaSource(source_.get(), nullptr, reader_.put()));
        com_ptr<IMFMediaType> type;
        check_hresult(reader_->GetCurrentMediaType(kStream, type.put()));
        check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &size.width, &size.height));
        GUID subtype;
        check_hresult(type->GetGUID(MF_MT_SUBTYPE, &subtype));
        CHECK(subtype == MFVideoFormat_NV12);
    }
    ~Viewer()
    {
        reader_ = nullptr;
        source_->Shutdown();
        device_->ShutdownObject();
    }

    void Read()
    {
        for (;;) {
            DWORD flags = 0;
            com_ptr<IMFSample> sample;
            check_hresult(reader_->ReadSample(kStream, 0, nullptr, &flags, nullptr, sample.put()));
            if (flags & MF_SOURCE_READERF_ERROR) check::Fail(__FILE__, __LINE__, "camera error");
            if (!sample) continue;
            com_ptr<IMFMediaBuffer> buffer;
            check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
            BYTE* data;
            DWORD length;
            check_hresult(buffer->Lock(&data, nullptr, &length));
            frame.assign(data, data + length);
            buffer->Unlock();
            CHECK_EQ(frame.size(), size_t(Nv12Bytes(size)));
            return;
        }
    }

    COLORREF At(uint32_t x, uint32_t y) const
    {
        const double Y = (frame[size_t(y) * size.width + x] - 16) / 219.0;
        const uint8_t* uv = &frame[size_t(size.width) * size.height + size_t(y / 2) * size.width + (x & ~1u)];
        const double u = (uv[0] - 128) / 224.0, v = (uv[1] - 128) / 224.0;
        auto byte = [](double c) { return BYTE(std::clamp(c * 255 + 0.5, 0.0, 255.0)); };
        return RGB(byte(Y + 1.5748 * v), byte(Y - 0.1873 * u - 0.4681 * v), byte(Y + 1.8556 * u));
    }

    bool WaitUntil(const std::function<bool()>& ready, DWORD ms = 5000)
    {
        const auto begin = GetTickCount64();
        do {
            Read();
            if (ready()) {
                std::printf("      after %llu ms\n", GetTickCount64() - begin);
                return true;
            }
        } while (GetTickCount64() < begin + ms);
        Save("failed");
        return false;
    }

    void Save(const std::string& name) const
    {
        std::ofstream(name + "." + std::to_string(size.width) + "x" + std::to_string(size.height) + ".nv12", std::ios::binary)
            .write(reinterpret_cast<const char*>(frame.data()), frame.size());
    }

    Size size;
    std::vector<uint8_t> frame;

private:
    static constexpr DWORD kStream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    com_ptr<IMFActivate> device_;
    com_ptr<IMFMediaSource> source_;
    com_ptr<IMFSourceReader> reader_;
};

bool Near(COLORREF a, COLORREF b)
{
    auto close = [](int x, int y) { return std::abs(x - y) <= 24; };
    return close(GetRValue(a), GetRValue(b)) && close(GetGValue(a), GetGValue(b)) && close(GetBValue(a), GetBValue(b));
}

// Is the desktop area `shown` in the camera picture, with the pattern where it should be?
bool ShowsPattern(const Viewer& v, const Pattern& p, RECT shown, Colours colours)
{
    const Size area{ uint32_t(shown.right - shown.left), uint32_t(shown.bottom - shown.top) };
    const Rect fit = FitRect(area, v.size);
    for (int i = 0; i < 4; ++i) {
        const POINT m = p.Middle(i);
        const uint32_t x = fit.x + uint32_t(m.x - shown.left) * fit.width / area.width;
        const uint32_t y = fit.y + uint32_t(m.y - shown.top) * fit.height / area.height;
        if (x >= v.size.width || y >= v.size.height || !Near(v.At(x, y), colours[i])) return false;
    }
    return true;
}
bool ShowsWholeWindow(const Viewer& v, const Pattern& p, Colours c = { kRed, kGreen, kBlue, kWhite })
{
    return ShowsPattern(v, p, p.Bounds(), c);
}
// The content alone fills the picture: its colours reach the top and side edges.
bool ShowsWindow(const Viewer& v, const Pattern& p, Colours c = { kRed, kGreen, kBlue, kWhite })
{
    RECT r;
    GetClientRect(p.Window(), &r);
    MapWindowPoints(p.Window(), nullptr, reinterpret_cast<POINT*>(&r), 2);
    if (!ShowsPattern(v, p, r, c)) return false;
    const Rect fit = FitRect({ uint32_t(r.right - r.left), uint32_t(r.bottom - r.top) }, v.size);
    return Near(v.At(fit.x + fit.width / 4, fit.y + 2), c[0]) && Near(v.At(fit.x + fit.width * 3 / 4, fit.y + 2), c[1])
        && Near(v.At(fit.x + 2, fit.y + fit.height / 4), c[0]) && Near(v.At(fit.x + fit.width - 4, fit.y + fit.height / 4), c[1]);
}

PROCESS_INFORMATION StartTestCopy(const Instance& instance = kTestInstance)
{
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION process{};
    std::wstring line = std::wstring(L"DeskCam.exe ") + kTestCopyOption;
    if (&instance == &kSecondTestInstance) line += std::wstring(L" ") + kSecondOption;
    CHECK(CreateProcessW(L"DeskCam.exe", line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &process));
    return process;
}

void ForgetSettings()
{
    RegDeleteTreeW(HKEY_CURRENT_USER, kTestInstance.settingsKey);
    RegDeleteTreeW(HKEY_CURRENT_USER, kSecondTestInstance.settingsKey);
}

// A test copy of DeskCam, driven through its windows.
class DeskCamApp {
public:
    explicit DeskCamApp(const Instance& i = kTestInstance) : instance(i)
    {
        CHECK(!Tray(instance));
        process = StartTestCopy(instance);
        if (!WaitFor([&] { return Tray(instance) && Picker(instance) && IsWindowVisible(Picker(instance)); })) { // Shown last, when complete.
            TerminateProcess(process.hProcess, 1); // No destructor runs after a failed constructor.
            check::Fail(__FILE__, __LINE__, "DeskCam did not open. Is this build set up? Run build\\DeskCam.exe --install");
        }
    }
    ~DeskCamApp()
    {
        TerminateProcess(process.hProcess, 1); // Does nothing when it has quit.
        WaitForSingleObject(process.hProcess, 5000); // Its windows and camera are gone after this.
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }

    static HWND Tray(const Instance& i = kTestInstance) { return FindWindowW(i.trayClass, nullptr); }
    static HWND Picker(const Instance& i = kTestInstance) { return FindWindowW(i.pickerClass, nullptr); }
    void Command(int id) const { SendMessageW(Tray(instance), WM_COMMAND, id, 0); }

    // An empty preview is black with grey text; every source in this test has strong colours.
    static bool PreviewHasPicture(HWND picker)
    {
        RECT list, client;
        GetWindowRect(GetDlgItem(picker, IDC_LIST), &list);
        MapWindowPoints(nullptr, picker, reinterpret_cast<POINT*>(&list), 2);
        GetClientRect(picker, &client);
        HDC dc = GetDC(picker);
        int coloured = 0;
        for (int y = 40; y < client.bottom - 60; y += 5)
            for (int x = list.right + 20; x < client.right - 20; x += 5) {
                const COLORREF c = GetPixel(dc, x, y);
                const int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
                if (std::max({ r, g, b }) - std::min({ r, g, b }) > 100) ++coloured;
            }
        ReleaseDC(picker, dc);
        return coloured > 50;
    }

    void Choose(const std::wstring& label, bool hasPicture = true) const
    {
        if (!Picker(instance)) PostMessageW(Tray(instance), WM_COMMAND, IDM_CHOOSE, 0);
        CHECK(WaitFor([&] { return Picker(instance) && IsWindowVisible(Picker(instance)); }));
        HWND picker = Picker(instance), list = GetDlgItem(picker, IDC_LIST);
        const auto at = SendMessageW(list, LB_FINDSTRING, WPARAM(-1), reinterpret_cast<LPARAM>(label.c_str()));
        CHECK(at != LB_ERR);
        SendMessageW(list, LB_SETCURSEL, at, 0);
        SendMessageW(picker, WM_COMMAND, MAKEWPARAM(IDC_LIST, LBN_SELCHANGE), reinterpret_cast<LPARAM>(list));
        CHECK_EQ(WaitFor([&] { return PreviewHasPicture(picker); }, hasPicture ? 10000 : 1500), hasPicture);
        PostMessageW(picker, WM_COMMAND, IDC_USE, 0);
        CHECK(WaitFor([&] { return !Picker(instance); }));
    }

    const Instance& instance;
    PROCESS_INFORMATION process{};
};

std::wstring MainMonitorLabel(RECT& area)
{
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &info);
    area = info.rcMonitor;
    std::wstring device = info.szDevice;
    return L"Monitor " + device.substr(device.find_first_of(L"0123456789")) + L"  (";
}
}

TEST(window_as_camera_from_pick_to_quit)
{
    Pattern pattern;
    DeskCamApp app;
    CHECK(DeskCams().empty()); // No source yet, so no camera.

    std::printf("    pick a window\n");
    app.Choose(kPatternTitle);
    {
        Viewer v;
        CHECK(v.size == k720);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        v.Save("window");

        std::printf("    the picture is live\n");
        const Colours other{ kWhite, kBlue, kGreen, kRed };
        pattern.Paint(other);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern, other); }));
        pattern.Paint({ kRed, kGreen, kBlue, kWhite });

        std::printf("    the window moves\n");
        pattern.Move(400, 300, 960, 540);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        for (int i = 0; i < 15; ++i) v.Read();
        CHECK(ShowsWindow(v, pattern));

        std::printf("    the window becomes tall: bars left and right\n");
        pattern.Move(200, 100, 400, 800);
        CHECK(v.WaitUntil([&] {
            return ShowsWindow(v, pattern) && Near(v.At(20, 360), kBlack) && Near(v.At(1260, 360), kBlack);
        }));
        v.Save("tall");

        std::printf("    the window becomes wide: bars above and below\n");
        pattern.Move(100, 100, 1400, 400);
        CHECK(v.WaitUntil([&] {
            return ShowsWindow(v, pattern) && Near(v.At(640, 10), kBlack) && Near(v.At(640, 710), kBlack);
        }));

        std::printf("    switch to a monitor in the same call\n");
        RECT monitor{};
        const auto label = MainMonitorLabel(monitor);
        app.Choose(label);
        CHECK(v.WaitUntil([&] { return ShowsPattern(v, pattern, monitor, { kRed, kGreen, kBlue, kWhite }); }));
        v.Save("monitor");

        std::printf("    and back to the window\n");
        app.Choose(kPatternTitle);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
    }

    std::printf("    a second call gets the picture though nothing moved\n");
    Sleep(3000);
    {
        Viewer v;
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
    }

    std::printf("    1920 x 1080\n");
    app.Command(IDM_1080P);
    {
        Viewer v;
        CHECK(v.size == k1080);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        v.Save("window");
    }
    app.Command(IDM_720P);

    std::printf("    stop and start\n");
    app.Command(IDM_TOGGLE);
    CHECK(WaitFor([] { return DeskCams().empty(); }));
    app.Command(IDM_TOGGLE);
    {
        Viewer v;
        CHECK(v.size == k720);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));

        std::printf("    the window closes: black\n");
        pattern.Close();
        CHECK(v.WaitUntil([&] { return Near(v.At(400, 300), kBlack) && Near(v.At(900, 500), kBlack); }));
    }

    std::printf("    quit\n");
    PostMessageW(app.Tray(), WM_COMMAND, IDM_QUIT, 0);
    CHECK_EQ(WaitForSingleObject(app.process.hProcess, 10000), DWORD(WAIT_OBJECT_0));
    CHECK(WaitFor([] { return DeskCams().empty(); }));
}

TEST(hide_title_bar_is_on_at_first_and_remembered)
{
    ForgetSettings();
    Pattern pattern;
    for (const bool hidden : { true, false, true }) {
        DeskCamApp app;
        app.Choose(kPatternTitle);
        Viewer v;
        const auto shows = [&](bool content) {
            return content ? ShowsWindow(v, pattern) : ShowsWholeWindow(v, pattern) && !ShowsWindow(v, pattern);
        };
        std::printf("    started with the title bar %s\n", hidden ? "hidden" : "shown");
        CHECK(v.WaitUntil([&] { return shows(hidden); }));
        v.Save(hidden ? "title-hidden" : "title-shown");

        if (hidden) {
            std::printf("    maximised\n");
            ShowWindow(pattern.Window(), SW_MAXIMIZE);
            CHECK(v.WaitUntil([&] { return IsZoomed(pattern.Window()) && shows(true); }));
            ShowWindow(pattern.Window(), SW_SHOWNOACTIVATE);
            CHECK(v.WaitUntil([&] { return !IsZoomed(pattern.Window()) && shows(true); }));
        }
        std::printf("    changed in the menu, with nothing moving\n");
        app.Command(IDM_HIDE_TITLE_BAR);
        CHECK(v.WaitUntil([&] { return shows(!hidden); }));
    }
}

// Receiving. The sender is a program of its own, as it would be on another machine.

namespace {
class Sender {
public:
    explicit Sender(std::wstring options = L"")
    {
        STARTUPINFOW si{ sizeof(si) };
        std::wstring line = L"deskcam_test_sender.exe " + options;
        CHECK(CreateProcessW(L"deskcam_test_sender.exe", line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &process_));
    }
    ~Sender()
    {
        Kill();
        CloseHandle(process_.hThread);
        CloseHandle(process_.hProcess);
    }
    void Kill() { TerminateProcess(process_.hProcess, 1); }
    // How it ended by itself, or STILL_ACTIVE.
    DWORD Result(DWORD ms) const
    {
        DWORD code = STILL_ACTIVE;
        WaitForSingleObject(process_.hProcess, ms);
        GetExitCodeProcess(process_.hProcess, &code);
        return code;
    }

private:
    PROCESS_INFORMATION process_{};
};

// The lines of the real tray menu, opened as by a click, or of one of its submenus. A checked one starts with
// "* ", and one that cannot be chosen with "- " in a submenu.
std::vector<std::string> MenuLines(DWORD process, const Instance& instance = kTestInstance, const std::string& submenu = "")
{
    const HWND tray = DeskCamApp::Tray(instance);
    const auto open = [&]() -> HWND {
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"#32768", nullptr)) != nullptr;) {
            DWORD owner = 0;
            GetWindowThreadProcessId(w, &owner);
            if (owner == process && IsWindowVisible(w)) return w;
        }
        return nullptr;
    };
    PostMessageW(tray, WM_APP + 1, 0, WM_CONTEXTMENU);
    CHECK(WaitFor([&] { return open() != nullptr; }));
    constexpr UINT kGetMenu = 0x01E1; // MN_GETHMENU
    const HMENU menu = reinterpret_cast<HMENU>(SendMessageW(open(), kGetMenu, 0, 0));
    const auto read = [](HMENU of, bool sub) {
        std::vector<std::string> lines;
        for (int i = 0; i < GetMenuItemCount(of); ++i) {
            wchar_t text[300]{};
            GetMenuStringW(of, UINT(i), text, ARRAYSIZE(text), MF_BYPOSITION);
            const UINT state = GetMenuState(of, UINT(i), MF_BYPOSITION);
            lines.push_back((state & MF_CHECKED ? "* " : sub && (state & MF_GRAYED) ? "- " : "") + winrt::to_string(text));
        }
        return lines;
    };
    auto lines = read(menu, false);
    if (!submenu.empty()) {
        const auto at = std::find(lines.begin(), lines.end(), submenu);
        const HMENU sub = at == lines.end() ? nullptr : GetSubMenu(menu, int(at - lines.begin()));
        if (sub) SendMessageW(tray, WM_INITMENUPOPUP, reinterpret_cast<WPARAM>(sub), 0); // As when it opens.
        lines = sub ? read(sub, true) : std::vector<std::string>{};
    }
    PostMessageW(tray, WM_CANCELMODE, 0, 0);
    CHECK(WaitFor([&] { return !open(); }));
    return lines;
}

// The menu gets the line at once or in a moment: a window or a picture may change just before the
// receiver, which has a thread of its own, says why.
bool MenuHas(DWORD process, const std::string& line, const Instance& instance = kTestInstance)
{
    std::vector<std::string> lines;
    const auto has = [&] {
        lines = MenuLines(process, instance);
        return std::find(lines.begin(), lines.end(), line) != lines.end();
    };
    if (WaitFor(has, 3000)) return true;
    for (const auto& l : lines) std::printf("      menu: %s\n", l.c_str());
    return false;
}
bool MenuHas(const DeskCamApp& app, const std::string& line) { return MenuHas(app.process.dwProcessId, line, app.instance); }

// Waits for the line, and shows the menu only when it does not come.
bool MenuGets(const DeskCamApp& app, const std::string& line)
{
    return WaitFor([&] {
        const auto lines = MenuLines(app.process.dwProcessId, app.instance);
        return std::find(lines.begin(), lines.end(), line) != lines.end();
    }) || MenuHas(app, line);
}

HWND QuestionWindow() { return FindWindowW(L"#32770", kTestInstance.cameraName); }

// Of the test copy only: the DeskCam a person is using has a dialog with the same title.
std::vector<HWND> AboutWindows(DWORD process)
{
    std::vector<HWND> found;
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"#32770", L"About DeskCam")) != nullptr;) {
        DWORD owner = 0;
        GetWindowThreadProcessId(w, &owner);
        if (owner == process && IsWindowVisible(w)) found.push_back(w);
    }
    return found;
}

bool PortIsOpen() { return testing::Client("127.0.0.1").Connected(); }

// The four quarters of the test sender's drawing. Its bar hides two of them at times.
bool ShowsDrawing(const Viewer& v)
{
    const uint32_t w = v.size.width, h = v.size.height;
    return Near(v.At(w / 4, h / 4), kRed) && Near(v.At(w * 3 / 4, h / 4), kGreen) && Near(v.At(w / 4, h * 3 / 4), kBlue)
        && Near(v.At(w * 3 / 4, h * 3 / 4), kWhite);
}
bool IsBlack(const Viewer& v)
{
    for (uint32_t y = 10; y < v.size.height; y += 100)
        for (uint32_t x = 10; x < v.size.width; x += 100)
            if (!Near(v.At(x, y), kBlack)) return false;
    return true;
}
// Where the black bar begins, or -1 when it is not in the picture.
int BarAt(const Viewer& v)
{
    for (uint32_t x = 0; x < v.size.width; x += 2)
        if (Near(v.At(x, v.size.height / 4), kBlack)) return int(x);
    return -1;
}
}

TEST(receive_the_picture_of_another_machine)
{
    ForgetSettings();
    DeskCamApp app;
    const DWORD process = app.process.dwProcessId;
    const auto toggle = [&] { PostMessageW(app.Tray(), WM_COMMAND, IDM_RECEIVE, 0); };

    std::printf("    off at first: a connection is refused\n");
    CHECK(MenuHas(process, "Receive from my machines"));
    CHECK(!PortIsOpen());

    std::printf("    on: black until a machine sends\n");
    toggle();
    CHECK(WaitFor(PortIsOpen));
    CHECK(MenuHas(process, "* Receive from my machines"));
    CHECK(MenuHas(process, "Waiting for one of your machines"));
    {
        Viewer v;
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));

        std::printf("    a new machine: nothing is shown until the owner allows it\n");
        Sender sender;
        CHECK(WaitFor([] { return QuestionWindow() && IsWindowVisible(QuestionWindow()); }));
        CHECK(MenuHas(process, "test-sender asks to send its picture"));
        for (int i = 0; i < 30; ++i) {
            v.Read();
            CHECK(IsBlack(v));
        }
        SendMessageW(QuestionWindow(), TDM_CLICK_BUTTON, IDC_ALLOW, 0);
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        v.Save("received");
        CHECK(WaitFor([] { return !QuestionWindow(); }));
        CHECK(MenuHas(process, "Receiving from test-sender (direct)"));

        std::printf("    it moves\n");
        std::vector<int> places;
        for (int i = 0; i < 60; ++i) {
            v.Read();
            const int x = BarAt(v);
            if (x >= 0 && (places.empty() || places.back() != x)) places.push_back(x);
        }
        std::printf("      %zu places of the bar in 60 frames\n", places.size());
        CHECK(places.size() > 40);

        std::printf("    the sender dies: black, and the menu says why\n");
        sender.Kill();
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        CHECK(MenuHas(process, "Black: The connection to test-sender was lost."));

        std::printf("    it comes back, without a question, and stops by itself\n");
        Sender again(L"--seconds 3");
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        CHECK(!QuestionWindow());
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        CHECK(MenuHas(process, "Black: test-sender stopped sending."));
    }

    std::printf("    1920 x 1080\n");
    app.Command(IDM_1080P);
    {
        Sender sender;
        Viewer v;
        CHECK(v.size == k1080);
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        v.Save("received");
    }
    app.Command(IDM_720P);

    std::printf("    bad samples are refused (receiver_tests has them all)\n");
    {
        Viewer v;
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        int count = 0;
        for (const auto& entry : std::filesystem::directory_iterator(DESKCAM_SAMPLES "/to-receiver/bad")) {
            if (entry.path().extension() != ".bin" || ++count % 6) continue; // Each one also shows a notification.
            std::printf("      %s\n", entry.path().filename().string().c_str());
            Sender bad(L"--file \"" + entry.path().wstring() + L"\"");
            CHECK_EQ(bad.Result(5000), DWORD(0)); // DeskCam closed the connection.
            CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        }
        CHECK(count > 20);
        CHECK_EQ(WaitForSingleObject(app.process.hProcess, 0), DWORD(WAIT_TIMEOUT)); // The app is still there.
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        Sender good;
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));

        std::printf("    a window on this PC takes over, and Receive is off\n");
        Pattern pattern;
        const Colours other{ kWhite, kBlue, kGreen, kRed }; // Not those of the sender's drawing.
        pattern.Paint(other);
        app.Choose(kPatternTitle);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern, other); }));
        CHECK(!PortIsOpen());
        CHECK(MenuHas(process, "Receive from my machines"));

        std::printf("    and the other machine again\n");
        toggle();
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        Sender last;
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        toggle();
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern, other); }));
        CHECK(!PortIsOpen());
        toggle();
        CHECK(WaitFor(PortIsOpen));
    }

    std::printf("    quit while it is on\n");
    PostMessageW(app.Tray(), WM_COMMAND, IDM_QUIT, 0);
    CHECK_EQ(WaitForSingleObject(app.process.hProcess, 10000), DWORD(WAIT_OBJECT_0));
    CHECK(!PortIsOpen());
}

TEST(receive_is_off_after_a_restart_and_the_machine_is_remembered)
{
    ForgetSettings();
    for (const bool first : { true, false }) {
        DeskCamApp app;
        CHECK(!PortIsOpen());
        PostMessageW(app.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
        CHECK(WaitFor(PortIsOpen));
        Viewer v;
        SetEnvironmentVariableW(L"DESKCAM_TEST_RELAYED", nullptr);
        Sender sender;
        if (first) {
            CHECK(WaitFor([] { return QuestionWindow() != nullptr; }));
            SendMessageW(QuestionWindow(), TDM_CLICK_BUTTON, IDC_ALLOW, 0);
        }
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        CHECK(!QuestionWindow());
        if (!first) { // Remove it in the menu.
            MenuLines(app.process.dwProcessId);
            PostMessageW(app.Tray(), WM_COMMAND, IDM_FORGET_FIRST, 0);
            CHECK(v.WaitUntil([&] { return IsBlack(v); }));
            CHECK(MenuHas(app.process.dwProcessId, "Black: You removed test-sender."));
        }
    } // The app is killed here, with Receive on.
}

TEST(a_refused_or_unanswered_machine_sends_nothing)
{
    ForgetSettings();
    SetEnvironmentVariableW(L"DESKCAM_TEST_RELAYED", L"1"); // The test copy and its stand-in for Tailscale get it from here.
    DeskCamApp app;
    SetEnvironmentVariableW(L"DESKCAM_TEST_RELAYED", nullptr);
    PostMessageW(app.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor(PortIsOpen));
    {
        Sender gone;
        CHECK(WaitFor([] { return QuestionWindow() != nullptr; }));
        gone.Kill();
        CHECK(WaitFor([] { return !QuestionWindow(); })); // Nobody is left to allow.
    }
    {
        Sender sender;
        CHECK(WaitFor([] { return QuestionWindow() != nullptr; }));
        PostMessageW(QuestionWindow(), WM_CLOSE, 0, 0); // Closed without an answer: no.
        CHECK(WaitFor([] { return !QuestionWindow(); }));
        CHECK(MenuGets(app, "Black: You refused test-sender.")); // The reason follows the closing a moment later.
    }
    Sender again;
    Sleep(1000);
    CHECK(!QuestionWindow());

    std::printf("    switched off and on, it may ask again; this link is relayed\n");
    PostMessageW(app.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor([] { return !PortIsOpen(); }));
    PostMessageW(app.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor(PortIsOpen));
    Sender sender;
    CHECK(WaitFor([] { return QuestionWindow() != nullptr; }));
    SendMessageW(QuestionWindow(), TDM_CLICK_BUTTON, IDC_ALLOW, 0);
    Viewer v;
    CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
    CHECK(MenuHas(app.process.dwProcessId, "Receiving from test-sender (relayed, slower)"));
}

// Sending: a second copy of DeskCam stands for the other machine. The first receives, as above.

namespace {
// Presses the machine with this name under "Send to".
void SendTo(const DeskCamApp& app, const std::string& name)
{
    const auto machines = MenuLines(app.process.dwProcessId, app.instance, "Send to");
    const auto at = std::find(machines.begin(), machines.end(), name);
    for (const auto& m : machines)
        if (at == machines.end()) std::printf("      Send to: %s\n", m.c_str());
    CHECK(at != machines.end());
    PostMessageW(DeskCamApp::Tray(app.instance), WM_COMMAND, IDM_SEND_FIRST + (at - machines.begin()), 0);
}

// The ports on this side of the connections that a program has made to `port`.
std::vector<int> ConnectionsTo(DWORD process, uint16_t port)
{
    DWORD size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_CONNECTIONS, 0);
    std::vector<uint8_t> memory(size + 4096);
    size = DWORD(memory.size());
    CHECK(!GetExtendedTcpTable(memory.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_CONNECTIONS, 0));
    const auto& table = *reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(memory.data());
    std::vector<int> found;
    for (DWORD i = 0; i < table.dwNumEntries; ++i) {
        const auto& row = table.table[i];
        if (row.dwOwningPid == process && row.dwState == MIB_TCP_STATE_ESTAB && ntohs(u_short(row.dwRemotePort)) == port)
            found.push_back(ntohs(u_short(row.dwLocalPort)));
    }
    return found;
}

void Allow(const Instance& instance)
{
    const auto question = [&] { return FindWindowW(L"#32770", instance.cameraName); };
    CHECK(WaitFor([&] { return question() && IsWindowVisible(question()); }));
    SendMessageW(question(), TDM_CLICK_BUTTON, IDC_ALLOW, 0);
}

bool ListensOn(uint16_t port) { return testing::Client("127.0.0.1", port).Connected(); }

// Where the bar of the pattern begins in the camera picture, or -1.
int PatternBarAt(const Viewer& v, const Pattern& p)
{
    RECT r;
    GetClientRect(p.Window(), &r);
    const Rect fit = FitRect({ uint32_t(r.right), uint32_t(r.bottom) }, v.size);
    for (uint32_t x = fit.x; x < fit.x + fit.width; x += 2)
        if (Near(v.At(x, fit.y + fit.height * 44 / 100), kBlack)) return int(x);
    return -1;
}
}

TEST(send_a_window_to_another_deskcam)
{
    ForgetSettings();
    Pattern pattern;
    DeskCamApp sender(kSecondTestInstance);
    const DWORD process = sender.process.dwProcessId;
    sender.Choose(kPatternTitle);

    std::printf("    off at first; only the owner's own computers are offered\n");
    CHECK(MenuHas(sender, "Send to"));
    CHECK(MenuLines(process, sender.instance, "Send to") == (std::vector<std::string>{ "test-linux", "- test-mac (offline)", "test-receiver" }));
    CHECK(ConnectionsTo(process, kTestInstance.port).empty());

    std::printf("    nobody receives: it gives up and says why\n");
    SendTo(sender, "test-receiver");
    CHECK(MenuGets(sender, "Send to"));
    CHECK(MenuHas(sender, "Not sending: test-receiver refused, is off or does not have Receive on."));

    std::printf("    a new machine: nothing goes out until it is allowed\n");
    auto receiver = std::make_unique<DeskCamApp>();
    PostMessageW(receiver->Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor(PortIsOpen));
    {
        Viewer v;
        SendTo(sender, "test-receiver");
        CHECK(WaitFor([&] { return QuestionWindow() != nullptr; }));
        CHECK(MenuHas(sender, "Waiting until test-receiver allows this PC"));
        CHECK(MenuHas(sender, "Stop sending"));
        Allow(kTestInstance);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        v.Save("sent");
        CHECK(MenuHas(sender, "Sending to test-receiver (direct)"));
        CHECK(MenuHas(*receiver, "Receiving from test-sender (direct)"));

        std::printf("    30 pictures a second\n");
        pattern.Run(true);
        CHECK(v.WaitUntil([&] { return PatternBarAt(v, pattern) >= 0; }));
        int changed = 0, before = -1;
        for (int i = 0; i < 90; ++i) {
            v.Read();
            const int now = PatternBarAt(v, pattern);
            changed += now != before;
            before = now;
        }
        std::printf("      %d new pictures in 90 of the camera\n", changed);
        CHECK(changed > 80);
        pattern.Run(false);

        std::printf("    another source: the connection stays\n");
        const auto connection = ConnectionsTo(process, kTestInstance.port);
        CHECK_EQ(connection.size(), size_t(1));
        RECT monitor{};
        const auto label = MainMonitorLabel(monitor);
        sender.Choose(label);
        CHECK(v.WaitUntil([&] { return ShowsPattern(v, pattern, monitor, { kRed, kGreen, kBlue, kWhite }); }));
        sender.Choose(kPatternTitle);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        CHECK(ConnectionsTo(process, kTestInstance.port) == connection);

        std::printf("    the title bar\n");
        sender.Command(IDM_HIDE_TITLE_BAR);
        CHECK(v.WaitUntil([&] { return ShowsWholeWindow(v, pattern) && !ShowsWindow(v, pattern); }));
        sender.Command(IDM_HIDE_TITLE_BAR);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));

        std::printf("    stop: black, and the receiver says why\n");
        sender.Command(IDM_STOP_SENDING);
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        CHECK(MenuHas(*receiver, "Black: test-sender stopped sending."));
        CHECK(MenuHas(sender, "Send to"));
        CHECK(ConnectionsTo(process, kTestInstance.port).empty());

        std::printf("    again, now without a question\n");
        SendTo(sender, "test-receiver");
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        CHECK(!QuestionWindow());
    }

    std::printf("    no app uses the camera there: nothing is sent\n");
    CHECK(MenuGets(sender, "Connected to test-receiver (direct), its camera is not in use"));

    std::printf("    1920 x 1080, as the receiver wants it\n");
    receiver->Command(IDM_1080P);
    {
        Viewer v;
        CHECK(v.size == k1080);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        v.Save("sent");
    }

    std::printf("    the other machine dies and comes back: the picture too, with nothing pressed here\n");
    receiver = nullptr;
    CHECK(MenuGets(sender, "Sending to test-receiver: The connection to test-receiver was lost. Trying again..."));
    receiver = std::make_unique<DeskCamApp>();
    PostMessageW(receiver->Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    {
        Viewer v;
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }, 40000));

        std::printf("    the source closes: black\n");
        pattern.Close();
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        CHECK(MenuHas(sender, "Sending to test-receiver (direct)"));
    }

    std::printf("    Receive is switched off there: sending stops and says why\n");
    PostMessageW(receiver->Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(MenuGets(sender, "Not sending: test-receiver switched Receive off."));

    std::printf("    quit while it is on\n");
    PostMessageW(receiver->Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor(PortIsOpen));
    SendTo(sender, "test-receiver");
    CHECK(MenuGets(*receiver, "Connected to test-sender (direct)"));
    PostMessageW(DeskCamApp::Tray(sender.instance), WM_COMMAND, IDM_QUIT, 0);
    CHECK_EQ(WaitForSingleObject(sender.process.hProcess, 10000), DWORD(WAIT_OBJECT_0));
    CHECK(MenuHas(*receiver, "Black: test-sender stopped sending."));
}

TEST(sending_is_off_after_a_restart)
{
    ForgetSettings();
    Pattern pattern;
    DeskCamApp receiver;
    PostMessageW(receiver.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor(PortIsOpen));
    for (const bool first : { true, false }) {
        DeskCamApp sender(kSecondTestInstance);
        sender.Choose(kPatternTitle);
        if (first) {
            SendTo(sender, "test-receiver");
            Allow(kTestInstance);
            CHECK(MenuGets(receiver, "Connected to test-sender (direct)"));
        } else {
            Sleep(1500);
            CHECK(MenuHas(sender, "Send to"));
            CHECK(ConnectionsTo(sender.process.dwProcessId, kTestInstance.port).empty());
            CHECK(MenuHas(receiver, "Waiting for one of your machines"));
        }
    } // It is killed here, while it sends.
}

TEST(two_machines_send_to_each_other_and_none_sends_on_what_it_got)
{
    ForgetSettings();
    constexpr wchar_t kOtherTitle[] = L"DeskCam e2e other pattern";
    Pattern ofFirst, ofSecond(kOtherTitle, { 300, 250 });
    const Colours other{ kWhite, kBlue, kGreen, kRed };
    ofSecond.Paint(other);
    DeskCamApp first, second(kSecondTestInstance);
    first.Choose(kPatternTitle);
    second.Choose(kOtherTitle);
    for (const auto* app : { &first, &second }) PostMessageW(DeskCamApp::Tray(app->instance), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor([] { return ListensOn(kTestInstance.port) && ListensOn(kSecondTestInstance.port); }));
    SendTo(first, "test-receiver");
    Allow(kSecondTestInstance);
    SendTo(second, "test-receiver");
    Allow(kTestInstance);

    Viewer atFirst(kTestInstance), atSecond(kSecondTestInstance);
    CHECK(atFirst.WaitUntil([&] { return ShowsWindow(atFirst, ofSecond, other); }));
    CHECK(atSecond.WaitUntil([&] { return ShowsWindow(atSecond, ofFirst); }));
    // Each still has its own source and not the one that came back.
    for (int i = 0; i < 60; ++i) {
        atFirst.Read();
        atSecond.Read();
        CHECK(ShowsWindow(atFirst, ofSecond, other) && ShowsWindow(atSecond, ofFirst));
    }
    atFirst.Save("both");
    CHECK(MenuHas(first, "Receiving from test-sender (direct)"));
    CHECK(MenuHas(first, "Sending to test-receiver (direct)"));

    std::printf("    another source while it does both: for the other machine, and receiving goes on\n");
    first.Choose(kOtherTitle);
    CHECK(atSecond.WaitUntil([&] { return ShowsWindow(atSecond, ofSecond, other); }));
    CHECK(MenuHas(first, "* Receive from my machines"));
    CHECK(MenuHas(first, "It gets: DeskCam e2e other pattern"));

    std::printf("    one stops sending: only that picture ends\n");
    first.Command(IDM_STOP_SENDING);
    CHECK(atSecond.WaitUntil([&] { return IsBlack(atSecond); }));
    CHECK(atFirst.WaitUntil([&] { return ShowsWindow(atFirst, ofSecond, other); }));
}

TEST(picker_lists_a_window_opened_after_it)
{
    DeskCamApp app;
    HWND list = GetDlgItem(app.Picker(), IDC_LIST);
    const auto find = [&](const wchar_t* label) {
        return SendMessageW(list, LB_FINDSTRING, WPARAM(-1), reinterpret_cast<LPARAM>(label));
    };
    SendMessageW(list, LB_SETCURSEL, find(L"Monitor "), 0);
    CHECK_EQ(find(kPatternTitle), LRESULT(LB_ERR));
    {
        Pattern pattern;
        SendMessageW(app.Picker(), WM_ACTIVATE, WA_ACTIVE, 0); // The person clicks the picker again.
        CHECK(find(kPatternTitle) != LB_ERR);
        CHECK_EQ(SendMessageW(list, LB_GETCURSEL, 0, 0), find(L"Monitor ")); // The choice is kept.
    }
    SendMessageW(app.Picker(), WM_ACTIVATE, WA_ACTIVE, 0);
    CHECK_EQ(find(kPatternTitle), LRESULT(LB_ERR));
    PostMessageW(app.Tray(), WM_COMMAND, IDM_QUIT, 0);
    CHECK_EQ(WaitForSingleObject(app.process.hProcess, 10000), DWORD(WAIT_OBJECT_0));
}

TEST(camera_disappears_when_the_app_is_killed)
{
    Pattern pattern;
    DeskCamApp app;
    app.Choose(kPatternTitle);
    CHECK(WaitFor([] { return DeskCams().size() == 1; }));
    TerminateProcess(app.process.hProcess, 1);
    CHECK(WaitFor([] { return DeskCams().empty(); }));
}

TEST(second_start_opens_the_picker_of_the_first)
{
    DeskCamApp app;
    SendMessageW(app.Picker(), WM_CLOSE, 0, 0);
    CHECK(!app.Picker());
    const PROCESS_INFORMATION second = StartTestCopy();
    CHECK_EQ(WaitForSingleObject(second.hProcess, 10000), DWORD(WAIT_OBJECT_0));
    CHECK(WaitFor([] { return DeskCamApp::Picker() != nullptr; }));
    PostMessageW(app.Tray(), WM_COMMAND, IDM_QUIT, 0);
    CHECK_EQ(WaitForSingleObject(app.process.hProcess, 10000), DWORD(WAIT_OBJECT_0));
}

// What the spec promises about windows, other apps, notifications, restarts, setup and Tailscale.

namespace {
// Lies over a window, whole and opaque, as another app's window would.
class Cover {
public:
    explicit Cover(RECT over)
    {
        thread_ = std::thread([this, over] {
            const HWND w = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP | SS_GRAYRECT,
                over.left - 20, over.top - 20, over.right - over.left + 40, over.bottom - over.top + 40, nullptr, nullptr, nullptr, nullptr);
            ShowWindow(w, SW_SHOWNOACTIVATE);
            UpdateWindow(w);
            window_ = w;
            MSG m;
            while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
            DestroyWindow(w);
        });
        while (!window_) Sleep(5);
    }
    ~Cover()
    {
        PostThreadMessageW(GetThreadId(thread_.native_handle()), WM_QUIT, 0, 0);
        thread_.join();
    }
    bool Hides(const Pattern& p) const
    {
        RECT mine, its = p.Bounds(), both;
        GetWindowRect(window_, &mine);
        if (!IntersectRect(&both, &mine, &its) || !EqualRect(&both, &its)) return false;
        for (HWND w = GetWindow(p.Window(), GW_HWNDPREV); w; w = GetWindow(w, GW_HWNDPREV))
            if (w == window_) return true; // Above it.
        return false;
    }

private:
    std::atomic<HWND> window_ = nullptr;
    std::thread thread_;
};

// Runs a program of the build folder to its end and returns its exit code.
DWORD RunToTheEnd(std::wstring line)
{
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION process{};
    CHECK(CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &process));
    CloseHandle(process.hThread);
    const winrt::handle ends{ process.hProcess };
    if (WaitForSingleObject(ends.get(), 60000) != WAIT_OBJECT_0) {
        TerminateProcess(ends.get(), 1);
        check::Fail(__FILE__, __LINE__, "a program did not end");
    }
    DWORD code = 1;
    GetExitCodeProcess(ends.get(), &code);
    return code;
}

// Another app: opens the camera, asks for one picture and ends. 0, or the error that Windows gave it.
constexpr char kSecondApp[] = "--second-app";
int SecondApp()
{
    try {
        Viewer v;
        v.Read();
        return 0;
    } catch (const winrt::hresult_error& e) {
        return e.code();
    } catch (const std::exception&) {
        return 1;
    }
}
DWORD RunSecondApp() { return RunToTheEnd(L"e2e_tests.exe " + std::wstring(kSecondApp, std::end(kSecondApp) - 1)); }

// Windows has no documented way to ask this. Unknown counts as off: then the test looks at the screen.
bool DoNotDisturb()
{
    using Query = LONG(NTAPI*)(const ULONG64*, const void*, const void*, ULONG*, void*, ULONG*);
    const auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryWnfStateData"));
    constexpr ULONG64 kQuietHoursProfile = 0x0D83063EA3BF1C75; // WNF_SHEL_QUIETHOURS_ACTIVE_PROFILE_CHANGED
    ULONG stamp = 0, profile = 0, size = sizeof(profile);
    return query && query(&kQuietHoursProfile, nullptr, nullptr, &stamp, &profile, &size) == 0 && size == sizeof(profile) && profile != 0;
}

// Is a notification with these two texts on the screen? Read as a screen reader does. Only the windows
// that Windows' own notifications use are looked at, and nothing of another app is kept or printed.
bool NotificationSays(const std::wstring& title, const std::wstring& text)
{
    static const auto automation = winrt::create_instance<IUIAutomation>(__uuidof(CUIAutomation));
    com_ptr<IUIAutomationCondition> everything;
    check_hresult(automation->CreateTrueCondition(everything.put()));
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"Windows.UI.Core.CoreWindow", nullptr)) != nullptr;) {
        com_ptr<IUIAutomationElement> root;
        com_ptr<IUIAutomationElementArray> parts;
        int count = 0;
        if (!IsWindowVisible(w) || FAILED(automation->ElementFromHandle(w, root.put())) || !root) continue;
        if (FAILED(root->FindAll(TreeScope_Descendants, everything.get(), parts.put())) || !parts) continue;
        parts->get_Length(&count);
        bool hasTitle = false, hasText = false;
        for (int i = 0; i < count; ++i) {
            com_ptr<IUIAutomationElement> part;
            BSTR name = nullptr;
            if (FAILED(parts->GetElement(i, part.put())) || FAILED(part->get_CurrentName(&name)) || !name) continue;
            hasTitle |= title == name;
            hasText |= text == name;
            SysFreeString(name);
        }
        if (hasTitle && hasText) return true;
    }
    return false;
}
}

TEST(a_notification_says_when_the_picture_ends)
{
    ForgetSettings();
    const bool hidden = DoNotDisturb();
    if (hidden) std::printf("    NOT LOOKED AT ON THE SCREEN: Do not disturb is on, so Windows takes notifications but hides them\n");
    std::optional<Pattern> pattern;
    pattern.emplace();
    DeskCamApp app;
    const auto shown = [&] { return reinterpret_cast<UINT_PTR>(GetPropW(app.Tray(), kNotificationsShown)); };
    // Windows says to DeskCam that it was shown, and it is on the screen in these words.
    const auto notified = [&](UINT_PTR count, const wchar_t* title, const wchar_t* text) {
        CHECK(WaitFor([&] { return shown() == count; }));
        CHECK(hidden || WaitFor([&] { return NotificationSays(title, text); }, 15000));
    };
    std::printf("    the source window closes\n");
    app.Choose(kPatternTitle);
    CHECK_EQ(shown(), UINT_PTR(0));
    pattern.reset();
    notified(1, L"The source was closed", L"The camera shows black. Choose another source from the DeskCam menu.");

    std::printf("    not while Receive is on\n");
    pattern.emplace();
    app.Choose(kPatternTitle);
    PostMessageW(app.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor(PortIsOpen));
    pattern.reset();
    Sleep(2000);
    CHECK_EQ(shown(), UINT_PTR(1));

    std::printf("    the other machine is lost\n");
    {
        Sender sender;
        CHECK(WaitFor([] { return QuestionWindow() && IsWindowVisible(QuestionWindow()); }));
        SendMessageW(QuestionWindow(), TDM_CLICK_BUTTON, IDC_ALLOW, 0);
        CHECK(WaitFor([] { return !QuestionWindow(); }));
        Sleep(500);
        CHECK(MenuHas(app.process.dwProcessId, "Connected to test-sender (direct)"));
        CHECK_EQ(shown(), UINT_PTR(1));
    }
    notified(2, L"The picture ended", L"The camera shows black. The connection to test-sender was lost.");

    std::printf("    the other machine stops\n");
    Sender sender(L"--seconds 2");
    notified(3, L"The picture ended", L"The camera shows black. test-sender stopped sending.");
}

// The camera of every DeskCam is one class in Windows, so removing it would take the owner's camera away.
// The test copy sets up and removes a class and a folder of its own, with the same code.
TEST(uninstall_undoes_the_setup_and_nothing_else)
{
    const auto dll_of = [](const wchar_t* clsid) {
        wchar_t path[MAX_PATH]{};
        DWORD size = sizeof(path);
        const auto key = L"SOFTWARE\\Classes\\CLSID\\" + std::wstring(clsid) + L"\\InprocServer32";
        return RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, path, &size) ? std::wstring() : std::wstring(path);
    };
    const auto has_class = [](const wchar_t* clsid) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (L"SOFTWARE\\Classes\\CLSID\\" + std::wstring(clsid)).c_str(), 0, KEY_READ, &key)) return false;
        RegCloseKey(key);
        return true;
    };
    const auto bytes = [](const std::wstring& file) {
        std::ifstream in(file.c_str(), std::ios::binary);
        return std::vector<char>{ std::istreambuf_iterator<char>(in), {} };
    };
    const std::wstring own = dll_of(kNormalInstance.setupClsid);
    const auto ownBytes = bytes(own);
    CHECK(!ownBytes.empty());
    CHECK(!has_class(kTestInstance.setupClsid));

    ForgetSettings();
    const DWORD height = 1080;
    CHECK(!RegSetKeyValueW(HKEY_CURRENT_USER, kTestInstance.settingsKey, L"Height", REG_DWORD, &height, sizeof(height)));
    CHECK(!RegSetKeyValueW(HKEY_CURRENT_USER, (std::wstring(kTestInstance.settingsKey) + L"\\Kept").c_str(), L"a", REG_DWORD, &height, sizeof(height)));

    const std::wstring copy = L"DeskCam.exe " + std::wstring(kTestCopyOption);
    CHECK_EQ(RunToTheEnd(copy + L" --install"), DWORD(0));
    const std::wstring dll = dll_of(kTestInstance.setupClsid);
    std::printf("      set up: %s\n", winrt::to_string(dll).c_str());
    const auto folder = std::filesystem::path(dll).parent_path();
    CHECK(folder.filename() == kTestInstance.setupFolder);
    CHECK(bytes(dll) == bytes(L"deskcam_source.dll"));

    CHECK_EQ(RunToTheEnd(copy + L" --uninstall"), DWORD(0));
    CHECK(!has_class(kTestInstance.setupClsid));
    CHECK(!std::filesystem::exists(folder));
    DWORD kept = 0, size = sizeof(kept);
    CHECK(!RegGetValueW(HKEY_CURRENT_USER, kTestInstance.settingsKey, L"Height", RRF_RT_REG_DWORD, nullptr, &kept, &size));
    CHECK(!RegGetValueW(HKEY_CURRENT_USER, (std::wstring(kTestInstance.settingsKey) + L"\\Kept").c_str(), L"a", RRF_RT_REG_DWORD, nullptr, &kept, &size));
    CHECK_EQ(RunToTheEnd(copy + L" --uninstall"), DWORD(0)); // With nothing left to remove.

    CHECK(dll_of(kNormalInstance.setupClsid) == own);
    CHECK(bytes(own) == ownBytes);
}

TEST(a_covered_window_stays_in_the_picture_and_goes_on_moving)
{
    Pattern pattern;
    DeskCamApp app;
    app.Choose(kPatternTitle);
    Viewer v;
    CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
    const Cover cover(pattern.Bounds());
    CHECK(WaitFor([&] { return cover.Hides(pattern); }));
    for (int i = 0; i < 30; ++i) {
        v.Read();
        CHECK(ShowsWindow(v, pattern));
    }
    std::printf("    what it draws under the other window is seen\n");
    const Colours other{ kWhite, kBlue, kGreen, kRed };
    pattern.Paint(other);
    const bool seen = v.WaitUntil([&] { return ShowsWindow(v, pattern, other); });
    CHECK(cover.Hides(pattern));
    v.Save("covered");
    pattern.Paint({ kRed, kGreen, kBlue, kWhite });
    CHECK(seen);
}

TEST(a_window_that_blocks_capture_is_black)
{
    for (const DWORD block : { WDA_MONITOR, WDA_EXCLUDEFROMCAPTURE }) {
        std::printf("    blocked with %lu before it is chosen\n", block);
        Pattern pattern;
        CHECK(SetWindowDisplayAffinity(pattern.Window(), block));
        DeskCamApp app;
        app.Choose(kPatternTitle, false);
        Viewer v;
        for (int i = 0; i < 45; ++i) {
            v.Read();
            CHECK(IsBlack(v));
        }
        for (int again = 0; again < 2; ++again) { // The window stands still all the time.
            std::printf("    allowed: the same call shows it\n");
            CHECK(SetWindowDisplayAffinity(pattern.Window(), WDA_NONE));
            CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
            std::printf("    blocked in the call\n");
            CHECK(SetWindowDisplayAffinity(pattern.Window(), block));
            CHECK(v.WaitUntil([&] { return IsBlack(v); }));
            for (int i = 0; i < 15; ++i) {
                v.Read();
                CHECK(IsBlack(v));
            }
        }
    }
}

TEST(a_second_app_is_refused_and_the_first_goes_on)
{
    Pattern pattern;
    DeskCamApp app;
    app.Choose(kPatternTitle);
    {
        Viewer v;
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        const DWORD answer = RunSecondApp();
        std::printf("      Windows told the second app 0x%08lX\n", answer);
        for (int i = 0; i < 30; ++i) {
            v.Read();
            CHECK(ShowsWindow(v, pattern));
        }
        CHECK(FAILED(HRESULT(answer)));
    }
    CHECK_EQ(RunSecondApp(), DWORD(0)); // Nobody else has it now.
}

TEST(the_resolution_is_remembered_after_a_restart)
{
    ForgetSettings();
    Pattern pattern;
    for (const Size size : { k720, k1080, k720 }) {
        DeskCamApp app;
        app.Choose(kPatternTitle);
        {
            Viewer v;
            std::printf("    started with %u x %u\n", v.size.width, v.size.height);
            CHECK(v.size == size);
            CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        }
        app.Command(size == k720 ? IDM_1080P : IDM_720P);
        PostMessageW(app.Tray(), WM_COMMAND, IDM_QUIT, 0);
        CHECK_EQ(WaitForSingleObject(app.process.hProcess, 10000), DWORD(WAIT_OBJECT_0));
    }
}

TEST(without_tailscale_the_menu_says_so_and_receive_starts_when_it_is_there)
{
    ForgetSettings();
    winrt::handle off{ CreateEventW(nullptr, TRUE, FALSE, testing::kNoTailscaleEvent) };
    CHECK(off);
    DeskCamApp app;
    const DWORD process = app.process.dwProcessId;
    PostMessageW(app.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    Sleep(4000); // It has looked twice.
    CHECK(MenuHas(process, "* Receive from my machines"));
    CHECK(MenuHas(process, "Cannot receive now"));
    CHECK(MenuHas(process, "Black: Tailscale is not running or not connected."));
    CHECK_EQ(testing::ListeningPorts(process), 0);

    off.close();
    const auto begin = GetTickCount64();
    CHECK(WaitFor([&] { return testing::ListeningPorts(process) == 1; }));
    std::printf("      listens %llu ms after Tailscale is there\n", GetTickCount64() - begin);
    CHECK(GetTickCount64() - begin < 5000);
    CHECK(MenuHas(process, "Waiting for one of your machines"));
}

TEST(about_opens_once_and_the_picture_goes_on)
{
    Pattern pattern;
    pattern.Paint({ kRed, kGreen, kBlue, kWhite }); // An earlier test may have left others.
    DeskCamApp app;
    app.Choose(kPatternTitle);
    const DWORD process = app.process.dwProcessId;
    const auto about = [&] { PostMessageW(app.Tray(), WM_COMMAND, IDM_ABOUT, 0); };
    CHECK(MenuHas(process, "About DeskCam"));
    {
        Viewer v;
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));

        // The colours change all the time, and each change must be in the picture soon.
        const auto live = [&] {
            const Colours one{ kWhite, kBlue, kGreen, kRed }, two{ kRed, kGreen, kBlue, kWhite };
            for (int i = 0; i < 6; ++i) {
                const Colours& c = i % 2 ? two : one;
                pattern.Paint(c);
                CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern, c); }, 1000));
            }
        };
        std::printf("    open\n");
        about();
        live();
        CHECK(WaitFor([&] { return AboutWindows(process).size() == 1; }));
        HWND dialog = AboutWindows(process).at(0);
        wchar_t version[100]{};
        GetDlgItemTextW(dialog, IDC_ABOUT_VERSION, version, ARRAYSIZE(version));
        std::printf("      %s\n", winrt::to_string(version).c_str());
        CHECK(std::wstring(version).starts_with(L"Version ") && std::wstring(version).ends_with(L" Beta"));

        std::printf("    choose it again\n");
        about();
        live();
        CHECK(AboutWindows(process) == std::vector<HWND>{ dialog });

        std::printf("    close\n");
        PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
        CHECK(WaitFor([&] { return AboutWindows(process).empty(); }));
        live();
    }

    std::printf("    quit while it is open\n");
    about();
    CHECK(WaitFor([&] { return AboutWindows(process).size() == 1; }));
    PostMessageW(app.Tray(), WM_COMMAND, IDM_QUIT, 0);
    CHECK_EQ(WaitForSingleObject(app.process.hProcess, 10000), DWORD(WAIT_OBJECT_0));
}

// A camera as the source. The installed camera is one of the project's own: a virtual camera from the same DLL as
// DeskCam's, with another name and other shared memory. No real camera is opened, here or in any other test.

namespace {
constexpr wchar_t kInstalledName[] = L"E2E installed camera";
constexpr wchar_t kInstalledSid[] = L"S-1-2-0"; // Everybody who signed in here: neither test copy uses it.

class InstalledCamera {
public:
    explicit InstalledCamera(Size size = k720)
    {
        check_hresult(MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_Session,
            MFVirtualCameraAccess_CurrentUser, kInstalledName, kSourceClsidText, nullptr, 0, camera_.put()));
        check_hresult(camera_->SetString(kAttrUserSid, kInstalledSid));
        check_hresult(camera_->SetUINT64(kAttrFrameSize, uint64_t(size.width) << 32 | size.height));
        check_hresult(camera_->Start(nullptr));
        CHECK(WaitFor([] { return DeskCams(kAsInstance).size() == 1; }));
        thread_ = std::jthread([this, size](std::stop_token stop) { Draw(stop, size); });
    }
    ~InstalledCamera() { Unplug(); }

    void Unplug()
    {
        if (!camera_) return;
        camera_->Remove();
        camera_->Shutdown();
        camera_ = nullptr;
        thread_ = {};
    }

    // Whether somebody takes its pictures: on a real camera, the light.
    bool IsOn() const { return on_; }

    // It under this name, for Viewer.
    static constexpr Instance kAsInstance{ nullptr, nullptr, nullptr, nullptr, kInstalledName, nullptr, nullptr, nullptr };

private:
    // Red and green above, blue and white below, so that a mirrored or turned picture is seen.
    void Draw(std::stop_token stop, Size size)
    {
        std::vector<uint8_t> nv12(Nv12Bytes(size));
        const Colours colours{ kRed, kGreen, kBlue, kWhite };
        for (uint32_t y = 0; y < size.height; ++y)
            for (uint32_t x = 0; x < size.width; ++x) {
                const COLORREF c = colours[(x >= size.width / 2) + 2 * (y >= size.height / 2)];
                const double r = GetRValue(c) / 255.0, g = GetGValue(c) / 255.0, b = GetBValue(c) / 255.0;
                const double l = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                nv12[size_t(y) * size.width + x] = uint8_t(16.5 + 219 * l);
                uint8_t* uv = &nv12[size_t(size.width) * size.height + size_t(y / 2) * size.width + (x & ~1u)];
                uv[0] = uint8_t(128.5 + 224 * (b - l) / 1.8556);
                uv[1] = uint8_t(128.5 + 224 * (r - l) / 1.5748);
            }
        std::unique_ptr<FrameWriter> writer;
        for (; !stop.stop_requested(); Sleep(30)) {
            if (!writer) writer = FrameWriter::Open(kInstalledSid);
            on_ = writer && writer->ReaderAlive(GetTickCount64() + kStaleMs - 300); // It took a picture 300 ms ago or later.
            if (writer) writer->Publish(size, nv12.data(), size.width, nv12.data() + size_t(size.width) * size.height, size.width);
            if (!on_) writer = nullptr;
        }
        on_ = false;
    }

    com_ptr<IMFVirtualCamera> camera_;
    std::atomic<bool> on_ = false;
    std::jthread thread_;
};

std::vector<std::wstring> ListedSources(const DeskCamApp& app)
{
    std::vector<std::wstring> lines;
    const HWND list = GetDlgItem(app.Picker(app.instance), IDC_LIST);
    for (LRESULT i = 0, n = SendMessageW(list, LB_GETCOUNT, 0, 0); i < n; ++i) {
        std::wstring text(size_t(SendMessageW(list, LB_GETTEXTLEN, i, 0)), L'\0');
        SendMessageW(list, LB_GETTEXT, i, reinterpret_cast<LPARAM>(text.data()));
        lines.push_back(text);
    }
    return lines;
}
bool Lists(const DeskCamApp& app, const std::wstring& start)
{
    const auto lines = ListedSources(app);
    return std::any_of(lines.begin(), lines.end(), [&](const auto& line) { return line.starts_with(start); });
}
void OpenPicker(const DeskCamApp& app)
{
    PostMessageW(app.Tray(app.instance), WM_COMMAND, IDM_CHOOSE, 0);
    CHECK(WaitFor([&] { return app.Picker(app.instance) && IsWindowVisible(app.Picker(app.instance)); }));
}
void Select(const DeskCamApp& app, const std::wstring& label)
{
    const HWND picker = app.Picker(app.instance), list = GetDlgItem(picker, IDC_LIST);
    const auto at = SendMessageW(list, LB_FINDSTRING, WPARAM(-1), reinterpret_cast<LPARAM>(label.c_str()));
    CHECK(at != LB_ERR);
    SendMessageW(list, LB_SETCURSEL, at, 0);
    SendMessageW(picker, WM_COMMAND, MAKEWPARAM(IDC_LIST, LBN_SELCHANGE), reinterpret_cast<LPARAM>(list));
}
UINT_PTR NotificationsOf(const DeskCamApp& app) { return reinterpret_cast<UINT_PTR>(GetPropW(app.Tray(app.instance), kNotificationsShown)); }

const std::wstring kInstalledLabel = std::wstring(L"Camera: ") + kInstalledName;
}

TEST(installed_camera_from_preview_to_unplugged)
{
    ForgetSettings();
    Pattern pattern;
    InstalledCamera camera;
    DeskCamApp app;

    std::printf("    cameras come last in the list, and DeskCam is not in it\n");
    const auto lines = ListedSources(app);
    const auto isCamera = [](const std::wstring& line) { return line.starts_with(L"Camera: "); };
    const auto first = std::find_if(lines.begin(), lines.end(), isCamera);
    CHECK(first != lines.end() && std::all_of(first, lines.end(), isCamera));
    CHECK(Lists(app, kInstalledLabel));
    Sleep(1000);
    CHECK(!camera.IsOn()); // Listing it does not open it.

    std::printf("    the preview shows it, and it goes off when the picker closes\n");
    Select(app, kInstalledLabel);
    CHECK(WaitFor([&] { return DeskCamApp::PreviewHasPicture(app.Picker()); }));
    CHECK(camera.IsOn());
    PostMessageW(app.Picker(), WM_COMMAND, IDCANCEL, 0);
    CHECK(WaitFor([&] { return !camera.IsOn(); }, 3000));

    std::printf("    chosen, it is on only while an app reads DeskCam\n");
    app.Choose(kInstalledLabel);
    CHECK(WaitFor([&] { return !camera.IsOn(); }, 3000));
    Sleep(1000);
    CHECK(!camera.IsOn());
    {
        Viewer v;
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        v.Save("camera");
        CHECK(camera.IsOn());

        std::printf("    DeskCam's own camera is not offered, now that it is there\n");
        OpenPicker(app);
        CHECK(Lists(app, kInstalledLabel));
        CHECK(!Lists(app, L"Camera: DeskCam"));

        std::printf("    the preview of the camera on air: both have the picture\n");
        CHECK(WaitFor([&] { return DeskCamApp::PreviewHasPicture(app.Picker()); }));
        for (int i = 0; i < 30; ++i) {
            v.Read();
            CHECK(ShowsDrawing(v));
        }
        PostMessageW(app.Picker(), WM_COMMAND, IDCANCEL, 0);
        for (int i = 0; i < 45; ++i) {
            v.Read();
            CHECK(ShowsDrawing(v));
        }

        std::printf("    to a window and back in the same call\n");
        app.Choose(kPatternTitle);
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern); }));
        pattern.Paint({ kWhite, kBlue, kGreen, kRed }); // Now the window and the camera are told apart.
        CHECK(v.WaitUntil([&] { return ShowsWindow(v, pattern, { kWhite, kBlue, kGreen, kRed }); }));
        CHECK(v.WaitUntil([&] { return !camera.IsOn(); }));
        app.Choose(kInstalledLabel);
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
    }
    std::printf("    the app closes: the camera goes off\n");
    const auto closed = GetTickCount64();
    CHECK(WaitFor([&] { return !camera.IsOn(); }));
    std::printf("      after %llu ms, of which 300 are the test's\n", GetTickCount64() - closed);
    CHECK(GetTickCount64() - closed < 3300);

    std::printf("    unplugged on air: black, a message, and the source is cleared\n");
    CHECK_EQ(NotificationsOf(app), UINT_PTR(0));
    {
        Viewer v;
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        camera.Unplug();
        CHECK(v.WaitUntil([&] { return IsBlack(v); }));
        CHECK(MenuGets(app, "No source"));
        CHECK(WaitFor([&] { return NotificationsOf(app) == 1; }));

        std::printf("    plugged in again: still black, until it is chosen\n");
        InstalledCamera again;
        const auto end = GetTickCount64() + 2000;
        while (GetTickCount64() < end) {
            v.Read();
            CHECK(IsBlack(v));
        }
        CHECK(!again.IsOn());
        app.Choose(kInstalledLabel);
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        CHECK_EQ(NotificationsOf(app), UINT_PTR(1));
    }
    PostMessageW(app.Tray(), WM_COMMAND, IDM_QUIT, 0);
    CHECK_EQ(WaitForSingleObject(app.process.hProcess, 10000), DWORD(WAIT_OBJECT_0));
}

TEST(installed_camera_comes_and_goes_in_the_open_picker)
{
    DeskCamApp app;
    CHECK(!Lists(app, kInstalledLabel));
    {
        InstalledCamera camera;
        CHECK(WaitFor([&] { return Lists(app, kInstalledLabel); })); // Without a click on the picker.
        Select(app, kInstalledLabel);
        CHECK(WaitFor([&] { return DeskCamApp::PreviewHasPicture(app.Picker()); }));
    }
    CHECK(WaitFor([&] { return !Lists(app, kInstalledLabel); }));
    CHECK(WaitFor([&] { return !DeskCamApp::PreviewHasPicture(app.Picker()); }));
    CHECK(!IsWindowEnabled(GetDlgItem(app.Picker(), IDC_USE)));
}

TEST(installed_camera_of_another_shape_gets_bars_in_both_sizes)
{
    ForgetSettings();
    InstalledCamera camera({ 640, 480 });
    DeskCamApp app;
    app.Choose(kInstalledLabel);
    for (const Size size : { k720, k1080 }) {
        app.Command(size == k720 ? IDM_720P : IDM_1080P);
        Viewer v;
        CHECK(v.size == size);
        const uint32_t w = size.width, h = size.height, bar = (w - h * 4 / 3) / 2;
        CHECK(v.WaitUntil([&] {
            return Near(v.At(bar + 8, 8), kRed) && Near(v.At(w - bar - 8, 8), kGreen) && Near(v.At(bar + 8, h - 8), kBlue)
                && Near(v.At(w - bar - 8, h - 8), kWhite);
        }));
        CHECK(Near(v.At(bar - 8, h / 2), kBlack) && Near(v.At(w - bar + 8, h / 2), kBlack));
        v.Save("camera-4x3");
    }
    ForgetSettings();
}

TEST(installed_camera_that_another_app_uses_is_tried_again)
{
    InstalledCamera camera;
    DeskCamApp app;
    app.Choose(kInstalledLabel);
    CHECK(WaitFor([&] { return !camera.IsOn(); }));
    auto other = std::make_unique<Viewer>(InstalledCamera::kAsInstance);
    other->Read();
    Viewer v;
    const std::string says = winrt::to_string(kInstalledName);
    const auto problem = [&] {
        v.Read();
        for (const auto& line : MenuLines(app.process.dwProcessId))
            if (line.starts_with(says) && line.ends_with(" gives no picture. Another app may be using it.")) return true;
        return false;
    };
    CHECK(WaitFor(problem));
    CHECK(v.WaitUntil([&] { return IsBlack(v); }));
    CHECK(WaitFor([&] { return NotificationsOf(app) == 1; }));
    const auto end = GetTickCount64() + 5000; // Two more attempts: no other message.
    while (GetTickCount64() < end) {
        v.Read();
        CHECK(IsBlack(v));
    }
    CHECK_EQ(NotificationsOf(app), UINT_PTR(1));

    std::printf("    the other app closes: the picture comes by itself\n");
    other = nullptr;
    CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
    CHECK(!problem());
}

TEST(installed_camera_is_sent_and_is_off_while_only_receiving)
{
    ForgetSettings();
    InstalledCamera camera;
    DeskCamApp sender(kSecondTestInstance), receiver;
    sender.Choose(kInstalledLabel);
    PostMessageW(receiver.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(WaitFor(PortIsOpen));
    {
        Viewer v;
        SendTo(sender, "test-receiver");
        Allow(kTestInstance);
        CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
        CHECK(camera.IsOn());
    }
    std::printf("    nobody uses the other machine's camera: off\n");
    CHECK(WaitFor([&] { return !camera.IsOn(); }, 5000));

    std::printf("    the receiver has the same camera as its own source: off while it receives\n");
    PostMessageW(sender.Tray(sender.instance), WM_COMMAND, IDM_STOP_SENDING, 0);
    PostMessageW(receiver.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    receiver.Choose(kInstalledLabel);
    Viewer v;
    CHECK(v.WaitUntil([&] { return ShowsDrawing(v); }));
    PostMessageW(receiver.Tray(), WM_COMMAND, IDM_RECEIVE, 0);
    CHECK(v.WaitUntil([&] { return IsBlack(v) && !camera.IsOn(); }));
}

// With a part of a name, only the tests that have it in theirs.
int main(int count, char** words)
{
    winrt::init_apartment();
    check_hresult(MFStartup(MF_VERSION));
    if (count > 1 && std::string(words[1]) == kSecondApp) return SecondApp();
    // Every run on this PC drives a test copy of the same names, also from another folder: one at a time.
    const winrt::handle turn{ CreateMutexW(nullptr, FALSE, L"Local\\DeskCam-e2e-tests") };
    if (WaitForSingleObject(turn.get(), 0) == WAIT_TIMEOUT) {
        std::printf("waiting for another run of this test\n");
        std::fflush(stdout);
        if (WaitForSingleObject(turn.get(), 10 * 60 * 1000) == WAIT_TIMEOUT) return 1;
    }
    // Work in the build folder, where DeskCam.exe and its DLL are.
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    *wcsrchr(path, L'\\') = 0;
    SetCurrentDirectoryW(path);
    ForgetSettings();
    const int result = check::RunAll(count > 1 ? words[1] : "");
    ForgetSettings();
    MFShutdown();
    return result;
}
