// Uses DeskCam as a person and a call app do: presses the real tray and picker
// controls, and reads the camera through the Windows camera service.
// Needs `DeskCam.exe --install` once. Opens a coloured window on the main monitor.
// It drives a test copy with its own camera, settings and window names, so a DeskCam
// that a person is using goes on undisturbed.
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>
#include <dwmapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include "app/ids.h"
#include "app/instance.h"
#include "check.h"
#include "core/camera_ids.h"
#include "core/geometry.h"

#include <array>
#include <atomic>
#include <cstdlib>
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
    Pattern()
    {
        thread_ = std::thread([this] {
            WNDCLASSW c{};
            c.lpfnWndProc = Proc;
            c.lpszClassName = L"DeskCamE2E";
            c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            RegisterClassW(&c);
            window_ = CreateWindowExW(WS_EX_TOPMOST, c.lpszClassName, kPatternTitle, WS_OVERLAPPEDWINDOW,
                100, 100, 960, 540, nullptr, nullptr, nullptr, nullptr);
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

    static inline std::array<std::atomic<COLORREF>, 4> colours{ kRed, kGreen, kBlue, kWhite };

private:
    static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
    {
        if (m == WM_DESTROY) PostQuitMessage(0);
        if (m == WM_SIZE) InvalidateRect(w, nullptr, FALSE);
        if (m == WM_PAINT) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(w, &ps);
            RECT r;
            GetClientRect(w, &r);
            for (int i = 0; i < 4; ++i) {
                RECT q{ i % 2 ? r.right / 2 : 0, i / 2 ? r.bottom / 2 : 0, i % 2 ? r.right : r.right / 2, i / 2 ? r.bottom : r.bottom / 2 };
                HBRUSH b = CreateSolidBrush(colours[i]);
                FillRect(dc, &q, b);
                DeleteObject(b);
            }
            EndPaint(w, &ps);
            return 0;
        }
        return DefWindowProcW(w, m, wp, lp);
    }

    std::atomic<HWND> window_ = nullptr;
    std::thread thread_;
};

// The camera as any Media Foundation app sees it.
std::vector<com_ptr<IMFActivate>> DeskCams()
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
        if (std::wstring(name).starts_with(kTestInstance.cameraName)) found.push_back(device);
    }
    CoTaskMemFree(list);
    return found;
}

class Viewer {
public:
    Viewer()
    {
        CHECK(WaitFor([] { return DeskCams().size() == 1; }));
        device_ = DeskCams().at(0);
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

PROCESS_INFORMATION StartTestCopy()
{
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION process{};
    std::wstring line = std::wstring(L"DeskCam.exe ") + kTestCopyOption;
    CHECK(CreateProcessW(L"DeskCam.exe", line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &process));
    return process;
}

void ForgetSettings() { RegDeleteTreeW(HKEY_CURRENT_USER, kTestInstance.settingsKey); }

// The test copy of DeskCam, driven through its windows.
class DeskCamApp {
public:
    DeskCamApp()
    {
        CHECK(!Tray());
        process = StartTestCopy();
        if (!WaitFor([] { return Tray() && Picker() && IsWindowVisible(Picker()); })) { // Shown last, when complete.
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

    static HWND Tray() { return FindWindowW(kTestInstance.trayClass, nullptr); }
    static HWND Picker() { return FindWindowW(kTestInstance.pickerClass, nullptr); }
    static void Command(int id) { SendMessageW(Tray(), WM_COMMAND, id, 0); }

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

    static void Choose(const std::wstring& label)
    {
        if (!Picker()) PostMessageW(Tray(), WM_COMMAND, IDM_CHOOSE, 0);
        CHECK(WaitFor([] { return Picker() && IsWindowVisible(Picker()); }));
        HWND picker = Picker(), list = GetDlgItem(picker, IDC_LIST);
        const auto at = SendMessageW(list, LB_FINDSTRING, WPARAM(-1), reinterpret_cast<LPARAM>(label.c_str()));
        CHECK(at != LB_ERR);
        SendMessageW(list, LB_SETCURSEL, at, 0);
        SendMessageW(picker, WM_COMMAND, MAKEWPARAM(IDC_LIST, LBN_SELCHANGE), reinterpret_cast<LPARAM>(list));
        CHECK(WaitFor([&] { return PreviewHasPicture(picker); }));
        PostMessageW(picker, WM_COMMAND, IDC_USE, 0);
        CHECK(WaitFor([] { return !Picker(); }));
    }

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

int main()
{
    winrt::init_apartment();
    check_hresult(MFStartup(MF_VERSION));
    // Work in the build folder, where DeskCam.exe and its DLL are.
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    *wcsrchr(path, L'\\') = 0;
    SetCurrentDirectoryW(path);
    ForgetSettings();
    const int result = check::RunAll();
    ForgetSettings();
    MFShutdown();
    return result;
}
