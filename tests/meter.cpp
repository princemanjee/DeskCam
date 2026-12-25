// deskcam_meter: the half of `bun run measure` that runs on Windows. Starts the test copy of DeskCam with the real
// Tailscale, turns Receive on, opens its camera as a call app does and says for every picture when it came and which
// time it shows.
//
//   deskcam_meter [--height 1080] [--seconds 60] [--allow] [--sleep 10] [--pictures folder] [--port n]
//   deskcam_meter --send <name in Tailscale> [--width 1920] [--seconds 60] [--port n]    sends a busy window instead
//   deskcam_meter --send <name> --receive [...]                                          both at once
//   deskcam_meter --clock                                                                the time, for every line read
//
// --no-camera is for a PC where DeskCam was never set up: this program then reads the memory that the camera reads,
// but more often than the camera, so that it sees every picture that the app hands over. All else is the same.
// --calm sends a window in which only the clock moves, as in one that a person reads.
// --allow presses Allow when the test copy asks. Without it, a person does. The picture is that of a busy window,
// tests/busy_window.h or that of the Mac: squares in its top left corner are the clock of the computer that sends.
// --port is for both ends, when the DeskCam that a person is using has the real port.
//
// It prints lines: "frame <arrived, us> <shown, ms, or 0> <1 if black>", "cpu <arrived, us> <seconds used so far>".
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>
#include <commctrl.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include "app/ids.h"
#include "app/instance.h"
#include "app/virtual_camera.h"
#include "busy_window.h"
#include "core/frame_channel.h"
#include "core/geometry.h"
#include "time_squares.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace deskcam;
using deskcam::testing::BusyWindow;
using deskcam::testing::TimeShown;
using winrt::check_hresult;
using winrt::com_ptr;

namespace {
bool WaitFor(const std::function<bool()>& ready, DWORD ms = 10000)
{
    for (const auto end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(20))
        if (ready()) return true;
    return ready();
}

[[noreturn]] void Fail(const char* why)
{
    std::fprintf(stderr, "%s\n", why);
    std::fflush(stderr);
    throw winrt::hresult_error(E_FAIL);
}

int64_t Now() { return testing::WallClock(); } // Microseconds since 1970, as the Mac counts them.

HWND Tray() { return FindWindowW(kTestInstance.trayClass, nullptr); }

class TestCopy {
public:
    TestCopy(bool tall, int port, bool withoutCamera)
    {
        if (Tray()) Fail("A test copy of DeskCam already runs. Quit it first.");
        STARTUPINFOW si{ sizeof(si) };
        std::wstring line = std::wstring(L"DeskCam.exe ") + kTestCopyOption + L" " + kRealTailscaleOption;
        if (port) line += std::wstring(L" ") + kPortOption + L" " + std::to_wstring(port);
        if (withoutCamera) line += std::wstring(L" ") + kNoCameraOption;
        if (!CreateProcessW(L"DeskCam.exe", line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &process_))
            Fail("DeskCam.exe did not start");
        // Windows ends it with this program, also when this one is killed.
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(job_.get(), process_.hProcess);
        if (!WaitFor([] { return Tray() && FindWindowW(kTestInstance.pickerClass, nullptr); })) Fail("The test copy did not open");
        SendMessageW(Tray(), WM_COMMAND, tall ? IDM_1080P : IDM_720P, 0);
    }
    ~TestCopy()
    {
        PostMessageW(Tray(), WM_COMMAND, IDM_QUIT, 0);
        if (WaitForSingleObject(process_.hProcess, 5000)) TerminateProcess(process_.hProcess, 1);
        WaitForSingleObject(process_.hProcess, 5000);
    }
    // Processor time that it has used so far.
    double Seconds() const
    {
        FILETIME made, ended, kernel, user;
        GetProcessTimes(process_.hProcess, &made, &ended, &kernel, &user);
        const auto ticks = [](FILETIME t) { return uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
        return double(ticks(kernel) + ticks(user)) / 1e7;
    }
    void Allow() const
    {
        if (HWND question = FindWindowW(L"#32770", kTestInstance.cameraName)) SendMessageW(question, TDM_CLICK_BUTTON, IDC_ALLOW, 0);
    }

    void Receive() const { PostMessageW(Tray(), WM_COMMAND, IDM_RECEIVE, 0); }

    // Presses the controls of the window for choosing a source.
    void Choose(const wchar_t* title) const
    {
        const HWND picker = FindWindowW(kTestInstance.pickerClass, nullptr), list = GetDlgItem(picker, IDC_LIST);
        LRESULT at = LB_ERR;
        if (!WaitFor([&] { return (at = SendMessageW(list, LB_FINDSTRING, WPARAM(-1), reinterpret_cast<LPARAM>(title))) != LB_ERR; }))
            Fail("The busy window is not in the list");
        SendMessageW(list, LB_SETCURSEL, at, 0);
        SendMessageW(picker, WM_COMMAND, MAKEWPARAM(IDC_LIST, LBN_SELCHANGE), reinterpret_cast<LPARAM>(list));
        if (!WaitFor([&] { return IsWindowEnabled(GetDlgItem(picker, IDC_USE)); })) Fail("The busy window cannot be chosen");
        PostMessageW(picker, WM_COMMAND, IDC_USE, 0);
        if (!WaitFor([] { return !FindWindowW(kTestInstance.pickerClass, nullptr); })) Fail("The choice was not taken");
    }

    // Chooses the machine under "Send to" in the real menu.
    void SendTo(const std::wstring& name) const
    {
        UINT item = 0;
        std::wstring seen;
        InMenu([&](HMENU menu) {
            for (int i = 0; i < GetMenuItemCount(menu); ++i) {
                const HMENU sub = Text(menu, i) == L"Send to" ? GetSubMenu(menu, i) : nullptr;
                if (!sub) continue;
                SendMessageW(Tray(), WM_INITMENUPOPUP, reinterpret_cast<WPARAM>(sub), 0); // As when it opens.
                for (int j = 0; j < GetMenuItemCount(sub); ++j) {
                    seen += L"\n  " + Text(sub, j);
                    if (Text(sub, j) == name) item = GetMenuItemID(sub, j);
                }
            }
        });
        if (!item) Fail(("It is not under \"Send to\":" + winrt::to_string(seen)).c_str());
        PostMessageW(Tray(), WM_COMMAND, item, 0);
    }

    // The grey lines of the menu: what DeskCam says that it does.
    std::string Says() const
    {
        std::wstring lines;
        InMenu([&](HMENU menu) {
            for (int i = 0; i < GetMenuItemCount(menu) && !(GetMenuState(menu, UINT(i), MF_BYPOSITION) & MF_SEPARATOR); ++i)
                lines += (i ? L" | " : L"") + Text(menu, i);
        });
        return winrt::to_string(lines);
    }

private:
    static std::wstring Text(HMENU menu, int at)
    {
        wchar_t text[300]{};
        GetMenuStringW(menu, UINT(at), text, ARRAYSIZE(text), MF_BYPOSITION);
        return text;
    }

    // Opens the menu as a click does, for a moment.
    void InMenu(const std::function<void(HMENU)>& look) const
    {
        const auto open = [&]() -> HWND {
            for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"#32768", nullptr)) != nullptr;) {
                DWORD owner = 0;
                GetWindowThreadProcessId(w, &owner);
                if (owner == process_.dwProcessId && IsWindowVisible(w)) return w;
            }
            return nullptr;
        };
        constexpr UINT kTrayMessage = WM_APP + 1, kGetMenu = 0x01E1; // MN_GETHMENU
        PostMessageW(Tray(), kTrayMessage, 0, WM_CONTEXTMENU);
        if (!WaitFor([&] { return open() != nullptr; })) Fail("The menu did not open");
        look(reinterpret_cast<HMENU>(SendMessageW(open(), kGetMenu, 0, 0)));
        PostMessageW(Tray(), WM_CANCELMODE, 0, 0);
        WaitFor([&] { return !open(); });
    }

    PROCESS_INFORMATION process_{};
    const winrt::handle job_{ CreateJobObjectW(nullptr, nullptr) };
};

// Where the pictures come from.
class Camera {
public:
    virtual ~Camera() = default;
    virtual Size FrameSize() const = 0;
    // Waits for the next picture and calls use(nv12, bytes, when it came). Sometimes there is none.
    virtual void Read(const std::function<void(const uint8_t*, size_t, int64_t)>& use) = 0;
};

com_ptr<IMFActivate> FindCamera()
{
    com_ptr<IMFAttributes> a;
    check_hresult(MFCreateAttributes(a.put(), 1));
    check_hresult(a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
    IMFActivate** list = nullptr;
    UINT32 count = 0;
    check_hresult(MFEnumDeviceSources(a.get(), &list, &count));
    com_ptr<IMFActivate> found;
    for (UINT32 i = 0; i < count; ++i) {
        com_ptr<IMFActivate> device;
        device.attach(list[i]);
        wchar_t name[256]{};
        device->GetString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, name, ARRAYSIZE(name), nullptr);
        if (std::wstring(name).starts_with(kTestInstance.cameraName)) found = device;
    }
    CoTaskMemFree(list);
    return found;
}

// The camera of the test copy, as a call app opens it.
class WindowsCamera : public Camera {
public:
    WindowsCamera()
    {
        if (!WaitFor([&] { return bool(device_ = FindCamera()); })) Fail("The camera of the test copy is not there");
        check_hresult(device_->ActivateObject(IID_PPV_ARGS(source_.put())));
        check_hresult(MFCreateSourceReaderFromMediaSource(source_.get(), nullptr, reader_.put()));
        com_ptr<IMFMediaType> type;
        check_hresult(reader_->GetCurrentMediaType(kStream, type.put()));
        check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &size_.width, &size_.height));
    }
    ~WindowsCamera() override
    {
        reader_ = nullptr;
        source_->Shutdown();
        device_->ShutdownObject();
    }
    Size FrameSize() const override { return size_; }
    void Read(const std::function<void(const uint8_t*, size_t, int64_t)>& use) override
    {
        DWORD flags = 0;
        com_ptr<IMFSample> sample;
        check_hresult(reader_->ReadSample(kStream, 0, nullptr, &flags, nullptr, sample.put()));
        const int64_t arrived = Now();
        if (flags & MF_SOURCE_READERF_ERROR) Fail("The camera stopped");
        if (!sample) return;
        com_ptr<IMFMediaBuffer> buffer;
        check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
        BYTE* data;
        DWORD length;
        check_hresult(buffer->Lock(&data, nullptr, &length));
        use(data, length, arrived);
        buffer->Unlock();
    }

private:
    static constexpr DWORD kStream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    com_ptr<IMFActivate> device_;
    com_ptr<IMFMediaSource> source_;
    com_ptr<IMFSourceReader> reader_;
    Size size_;
};

// In place of the camera, which Windows does not have here.
class SharedMemory : public Camera {
public:
    explicit SharedMemory(Size size) : size_(size), reader_(FrameReader::Create(LogonSid(), size)), picture_(Nv12Bytes(size))
    {
        if (!reader_) Fail("The memory between the app and the camera could not be made");
        LARGE_INTEGER now;
        now.QuadPart = -1;
        SetWaitableTimer(timer_.get(), &now, 8, nullptr, nullptr, FALSE);
    }
    Size FrameSize() const override { return size_; }
    void Read(const std::function<void(const uint8_t*, size_t, int64_t)>& use) override
    {
        WaitForSingleObject(timer_.get(), 1000);
        if (reader_->Read(picture_.data())) use(picture_.data(), picture_.size(), Now());
    }

private:
    const Size size_;
    const std::unique_ptr<FrameReader> reader_;
    std::vector<uint8_t> picture_;
    const winrt::handle timer_{ CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS) };
};

struct Wishes {
    int height = 720, width = 1920, seconds = 60, sleepAt = 0, port = 0;
    bool allow = false, receive = false, noCamera = false, calm = false;
    std::string folder, sendTo;
};

// Sends the busy window until the time is up.
void Send(const TestCopy& app, const Wishes& wishes)
{
    for (int second = 0; second < wishes.seconds; ++second) {
        Sleep(1000);
        // Not more often: opening the menu takes the keyboard for a moment.
        if (second == 5 || second == wishes.seconds - 2)
            std::printf("says %d s: %s; %.1f s of processor time\n", second, app.Says().c_str(), app.Seconds());
        std::fflush(stdout);
    }
}

void Measure(const Wishes& wishes)
{
    const auto& [height, width, seconds, sleepFirst, port, allow, receive, noCamera, calm, folder, sendTo] = wishes;
    int sleepAt = sleepFirst;
    std::unique_ptr<BusyWindow> busy;
    if (!sendTo.empty()) busy = std::make_unique<BusyWindow>(width, calm);
    const TestCopy app(height == 1080, port, noCamera);
    if (busy) {
        app.Choose(BusyWindow::kTitle);
        if (!receive) {
            app.SendTo(std::wstring(winrt::to_hstring(sendTo)));
            return Send(app, wishes);
        }
    }
    app.Receive();
    std::jthread sending; // The other computer may not receive yet: then DeskCam gives up, and is asked again.
    if (busy) sending = std::jthread([&app, to = std::wstring(winrt::to_hstring(sendTo))](std::stop_token stop) {
        while (!stop.stop_requested()) {
            try {
                if (app.Says().find("ending to ") == std::string::npos) app.SendTo(to);
            } catch (const winrt::hresult_error&) {
            }
            for (int i = 0; i < 30 && !stop.stop_requested(); ++i) Sleep(100);
            if (app.Says().find("Sending to ") != std::string::npos) return;
        }
    });
    std::unique_ptr<Camera> camera;
    if (noCamera) camera = std::make_unique<SharedMemory>(height == 1080 ? Size{ 1920, 1080 } : Size{ 1280, 720 });
    else camera = std::make_unique<WindowsCamera>();
    const Size size = camera->FrameSize();
    std::printf("ready %ux%u\n", size.width, size.height);
    std::fflush(stdout);

    const uint64_t start = GetTickCount64();
    bool asleep = false;
    uint64_t nextCpu = 0, nextLook = 0, nextPicture = 0;
    for (const uint64_t end = GetTickCount64() + uint64_t(seconds) * 1000; GetTickCount64() < end;) {
        camera->Read([&](const uint8_t* data, size_t length, int64_t arrived) {
            const bool black = std::all_of(data, data + size_t(size.width) * size.height, [](BYTE y) { return y < 24; });
            if (const uint64_t tick = GetTickCount64(); !black && !folder.empty() && tick >= nextPicture) {
                nextPicture = tick + 5000;
                std::ofstream(folder + "\\" + std::to_string(arrived / 1000) + ".nv12", std::ios::binary)
                    .write(reinterpret_cast<const char*>(data), std::streamsize(length));
            }
            std::printf("frame %lld %llu %d\n", arrived, black ? 0 : TimeShown(data, size.width), black);
            std::fflush(stdout);
        });
        const uint64_t tick = GetTickCount64();
        if (tick >= nextCpu) {
            nextCpu = tick + 1000;
            std::printf("cpu %lld %.4f\n", Now(), app.Seconds());
        }
        // What Windows tells every window. Five seconds later the PC is awake again.
        if (sleepAt && tick >= start + uint64_t(sleepAt) * 1000) {
            PostMessageW(Tray(), WM_POWERBROADCAST, asleep ? PBT_APMRESUMEAUTOMATIC : PBT_APMSUSPEND, 0);
            sleepAt = asleep ? 0 : sleepAt + 5;
            asleep = true;
        }
        if (allow && tick >= nextLook) {
            nextLook = tick + 200;
            app.Allow();
        }
    }
    sending = {};
    std::fprintf(stderr, "The menu at the end: %s\n", app.Says().c_str());
}
}

int main(int count, char** words)
{
    Wishes wishes;
    for (int i = 1; i < count; ++i) {
        const std::string option = words[i];
        if (option == "--allow") wishes.allow = true;
        else if (option == "--receive") wishes.receive = true;
        else if (option == "--no-camera") wishes.noCamera = true;
        else if (option == "--calm") wishes.calm = true;
        else if (option == "--clock") {
            for (std::string line; std::getline(std::cin, line);) {
                std::printf("%.3f\n", double(Now()) / 1000);
                std::fflush(stdout);
            }
            return 0;
        }
        else if (option == "--height" && i + 1 < count) wishes.height = std::atoi(words[++i]);
        else if (option == "--width" && i + 1 < count) wishes.width = std::atoi(words[++i]);
        else if (option == "--port" && i + 1 < count) wishes.port = std::atoi(words[++i]);
        else if (option == "--seconds" && i + 1 < count) wishes.seconds = std::atoi(words[++i]);
        else if (option == "--sleep" && i + 1 < count) wishes.sleepAt = std::atoi(words[++i]);
        else if (option == "--pictures" && i + 1 < count) wishes.folder = words[++i];
        else if (option == "--send" && i + 1 < count) wishes.sendTo = words[++i];
    }
    wchar_t path[MAX_PATH]; // DeskCam.exe and its DLL are beside this program.
    GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    *wcsrchr(path, L'\\') = 0;
    SetCurrentDirectoryW(path);
    winrt::init_apartment();
    check_hresult(MFStartup(MF_VERSION));
    try {
        Measure(wishes);
    } catch (const winrt::hresult_error& e) {
        std::fprintf(stderr, "%ls\n", e.message().c_str());
        return 1;
    }
    return 0;
}
