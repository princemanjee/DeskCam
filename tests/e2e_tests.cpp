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
#include <commctrl.h>

#include "sender.h"

#include "app/ids.h"
#include "app/instance.h"
#include "check.h"
#include "core/camera_ids.h"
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

    void Choose(const std::wstring& label) const
    {
        if (!Picker(instance)) PostMessageW(Tray(instance), WM_COMMAND, IDM_CHOOSE, 0);
        CHECK(WaitFor([&] { return Picker(instance) && IsWindowVisible(Picker(instance)); }));
        HWND picker = Picker(instance), list = GetDlgItem(picker, IDC_LIST);
        const auto at = SendMessageW(list, LB_FINDSTRING, WPARAM(-1), reinterpret_cast<LPARAM>(label.c_str()));
        CHECK(at != LB_ERR);
        SendMessageW(list, LB_SETCURSEL, at, 0);
        SendMessageW(picker, WM_COMMAND, MAKEWPARAM(IDC_LIST, LBN_SELCHANGE), reinterpret_cast<LPARAM>(list));
        CHECK(WaitFor([&] { return PreviewHasPicture(picker); }));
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

bool MenuHas(DWORD process, const std::string& line, const Instance& instance = kTestInstance)
{
    const auto lines = MenuLines(process, instance);
    if (std::find(lines.begin(), lines.end(), line) != lines.end()) return true;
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
    CHECK(MenuLines(process, sender.instance, "Send to") == (std::vector<std::string>{ "- test-mac (offline)", "test-receiver" }));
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

// With a part of a name, only the tests that have it in theirs.
int main(int count, char** words)
{
    winrt::init_apartment();
    check_hresult(MFStartup(MF_VERSION));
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
