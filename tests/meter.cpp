// deskcam_meter: the PC's half of `bun run measure`. Starts the test copy of DeskCam with the real Tailscale, turns
// Receive on, opens its camera as a call app does and says for every picture when it came and which time it shows.
//
//   deskcam_meter [--height 1080] [--seconds 60] [--allow] [--sleep 10] [--pictures folder]
//
// --allow presses Allow when the test copy asks. Without it, a person does. The picture is that of the busy window
// of mac/Tests/e2e/busy.swift: 48 black or white squares in its top left corner are the clock of the Mac.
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
#include "core/geometry.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

using namespace deskcam;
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

int64_t Now() // Microseconds since 1970, as the Mac counts them.
{
    FILETIME t;
    GetSystemTimePreciseAsFileTime(&t);
    return (int64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10 - 11'644'473'600'000'000;
}

HWND Tray() { return FindWindowW(kTestInstance.trayClass, nullptr); }

class TestCopy {
public:
    explicit TestCopy(bool tall)
    {
        if (Tray()) Fail("A test copy of DeskCam already runs. Quit it first.");
        STARTUPINFOW si{ sizeof(si) };
        std::wstring line = std::wstring(L"DeskCam.exe ") + kTestCopyOption + L" " + kRealTailscaleOption;
        if (!CreateProcessW(L"DeskCam.exe", line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &process_))
            Fail("DeskCam.exe did not start");
        if (!WaitFor([] { return Tray() && FindWindowW(kTestInstance.pickerClass, nullptr); })) Fail("The test copy did not open");
        SendMessageW(Tray(), WM_COMMAND, tall ? IDM_1080P : IDM_720P, 0);
        PostMessageW(Tray(), WM_COMMAND, IDM_RECEIVE, 0);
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

private:
    PROCESS_INFORMATION process_{};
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

// The time in the squares, or 0 when they cannot be read.
uint64_t TimeShown(const uint8_t* y, Size size)
{
    const uint32_t cell = size.width / 80;
    uint64_t code = 0;
    for (uint32_t i = 0; i < 48; ++i) {
        const uint8_t luma = y[size_t(cell / 2) * size.width + i * cell + cell / 2];
        if (luma > 90 && luma < 160) return 0;
        code = code << 1 | (luma > 125);
    }
    const uint64_t time = code >> 6;
    uint64_t sum = 0;
    for (int i = 0; i < 7; ++i) sum += time >> (6 * i) & 63;
    return (sum & 63) == (code & 63) ? time : 0;
}

void Measure(int height, int seconds, bool allow, int sleepAt, const std::string& folder)
{
    const TestCopy app(height == 1080);
    com_ptr<IMFActivate> device;
    if (!WaitFor([&] { return bool(device = FindCamera()); })) Fail("The camera of the test copy is not there");
    com_ptr<IMFMediaSource> source;
    check_hresult(device->ActivateObject(IID_PPV_ARGS(source.put())));
    com_ptr<IMFSourceReader> reader;
    check_hresult(MFCreateSourceReaderFromMediaSource(source.get(), nullptr, reader.put()));
    constexpr DWORD kStream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    com_ptr<IMFMediaType> type;
    check_hresult(reader->GetCurrentMediaType(kStream, type.put()));
    Size size;
    check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &size.width, &size.height));
    std::printf("ready %ux%u\n", size.width, size.height);
    std::fflush(stdout);

    const uint64_t start = GetTickCount64();
    bool asleep = false;
    uint64_t nextCpu = 0, nextLook = 0, nextPicture = 0;
    for (const uint64_t end = GetTickCount64() + uint64_t(seconds) * 1000; GetTickCount64() < end;) {
        DWORD flags = 0;
        com_ptr<IMFSample> sample;
        check_hresult(reader->ReadSample(kStream, 0, nullptr, &flags, nullptr, sample.put()));
        const int64_t arrived = Now();
        if (flags & MF_SOURCE_READERF_ERROR) Fail("The camera stopped");
        const uint64_t tick = GetTickCount64();
        if (tick >= nextCpu) {
            nextCpu = tick + 1000;
            std::printf("cpu %lld %.4f\n", arrived, app.Seconds());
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
        if (!sample) continue;
        com_ptr<IMFMediaBuffer> buffer;
        check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
        BYTE* data;
        DWORD length;
        check_hresult(buffer->Lock(&data, nullptr, &length));
        const bool black = std::all_of(data, data + size_t(size.width) * size.height, [](BYTE y) { return y < 24; });
        const uint64_t shown = black ? 0 : TimeShown(data, size);
        if (!black && !folder.empty() && tick >= nextPicture) {
            nextPicture = tick + 5000;
            std::ofstream(folder + "\\" + std::to_string(arrived / 1000) + ".nv12", std::ios::binary).write(reinterpret_cast<const char*>(data), length);
        }
        buffer->Unlock();
        std::printf("frame %lld %llu %d\n", arrived, shown, black);
        std::fflush(stdout);
    }
    reader = nullptr;
    source->Shutdown();
    device->ShutdownObject();
}
}

int main(int count, char** words)
{
    int height = 720, seconds = 60, sleepAt = 0;
    bool allow = false;
    std::string folder;
    for (int i = 1; i < count; ++i) {
        const std::string option = words[i];
        if (option == "--allow") allow = true;
        else if (option == "--height" && i + 1 < count) height = std::atoi(words[++i]);
        else if (option == "--seconds" && i + 1 < count) seconds = std::atoi(words[++i]);
        else if (option == "--sleep" && i + 1 < count) sleepAt = std::atoi(words[++i]);
        else if (option == "--pictures" && i + 1 < count) folder = words[++i];
    }
    wchar_t path[MAX_PATH]; // DeskCam.exe and its DLL are beside this program.
    GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    *wcsrchr(path, L'\\') = 0;
    SetCurrentDirectoryW(path);
    winrt::init_apartment();
    check_hresult(MFStartup(MF_VERSION));
    try {
        Measure(height, seconds, allow, sleepAt, folder);
    } catch (const winrt::hresult_error& e) {
        std::fprintf(stderr, "%ls\n", e.message().c_str());
        return 1;
    }
    return 0;
}
