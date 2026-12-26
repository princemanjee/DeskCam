// deskcam_unseen: sends or receives as DeskCam.exe does, but shows nothing on the screen, for a PC that somebody is
// using. It has the app's own sender and receiver, encoder and decoder. The picture is the one of tests/busy_window.h,
// drawn into memory, and what comes is read where the camera would get it. Not in it: DeskCam.exe itself, with its
// capture of a window, its tray and its camera.
//
//   deskcam_unseen receive <port> [--height 1080] [--seconds 60] [--pictures folder]
//   deskcam_unseen send <port> [--seconds 60]
//
// Both use 127.0.0.1 only, where no other machine can come and where Windows asks nothing about its firewall. The other
// computer is at the end of an ssh tunnel (ssh -R or -L), and made-up answers stand in for Tailscale.
//
// `receive` prints the lines of deskcam_meter, for the report of scripts/measure.ts.
#include <unknwn.h>
#include <winrt/base.h>

#include "app/feed.h"
#include "app/feed_sender.h"
#include "app/machines.h"
#include "app/receiver.h"
#include "busy_window.h"
#include "time_squares.h"

#include <mfapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

using namespace deskcam;
using namespace deskcam::testing;

namespace {
// The other end is the owner's computer "other".
std::optional<std::string> MadeUpAnswer(const std::wstring& arguments, HANDLE)
{
    if (arguments == L"status --json")
        return R"({"BackendState":"Running","Self":{"ID":"nPC","UserID":7,"TailscaleIPs":["100.64.0.1"]},"Peer":{"k":{"ID":"nOTHER","CurAddr":"192.0.2.2:41641","Relay":"test"}}})";
    if (!arguments.starts_with(L"whois --json --proto tcp 127.0.0.1:")) return std::nullopt;
    return R"({"Node":{"StableID":"nOTHER","User":7,"Addresses":["127.0.0.1/32"],"ComputedName":"other"},"UserProfile":{"ID":7}})";
}

// The busy picture in the size that the other side asks for.
class Drawn : public Pictures {
public:
    bool Next(Size size, std::vector<uint8_t>& nv12) override
    {
        if (!picture_ || size != size_) picture_ = std::make_unique<BusyPicture>(int(size.width), false);
        size_ = size;
        picture_->Draw();
        const uint32_t* from = picture_->Pixels();
        nv12.resize(Nv12Bytes(size));
        const size_t width = size.width, height = size.height;
        uint8_t* const y = nv12.data(), *const uv = y + width * height;
        // BT.709, 16 to 235, as DeskCam's own pictures. Colour: one pixel of each four.
        for (size_t i = 0; i < width * height; ++i) {
            const int b = from[i] & 255, g = from[i] >> 8 & 255, r = from[i] >> 16 & 255;
            y[i] = uint8_t(16 + (47 * r + 157 * g + 16 * b + 128) / 256);
        }
        for (size_t row = 0; row < height; row += 2)
            for (size_t x = 0; x < width; x += 2) {
                const uint32_t p = from[row * width + x];
                const int b = p & 255, g = p >> 8 & 255, r = p >> 16 & 255;
                uint8_t* const to = uv + row / 2 * width + x;
                to[0] = uint8_t(128 + (-26 * r - 86 * g + 112 * b) / 256);
                to[1] = uint8_t(128 + (112 * r - 102 * g - 10 * b) / 256);
            }
        return true;
    }
    void Rest() override { picture_ = nullptr; }

private:
    std::unique_ptr<BusyPicture> picture_;
    Size size_{};
};

int Send(uint16_t port, int seconds)
{
    SenderOptions options;
    options.tailscale = MadeUpAnswer;
    options.address = "127.0.0.1";
    options.port = port;
    FeedSender sender(std::move(options), Peer{ "nOTHER", "other", "100.64.0.2", true }, std::make_unique<Drawn>(), [] {});
    std::string said;
    for (const uint64_t end = GetTickCount64() + uint64_t(seconds) * 1000; GetTickCount64() < end; Sleep(50)) {
        const auto status = sender.Status();
        if (const auto line = winrt::to_string(StatusLine(status)) + (status.inUse ? ", in use" : ""); line != said) {
            said = line;
            std::printf("%s\n", said.c_str());
            std::fflush(stdout);
        }
        if (status.state == SenderStatus::State::Off) return 1;
    }
    return 0;
}

double SecondsUsed()
{
    FILETIME made, ended, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &made, &ended, &kernel, &user);
    const auto ticks = [](FILETIME t) { return uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
    return double(ticks(kernel) + ticks(user)) / 1e7;
}

int Receive(uint16_t port, Size size, int seconds, const std::string& folder)
{
    // Its own list of allowed machines, which is gone at the end.
    const std::wstring key = L"Software\\DeskCam-unseen-" + std::to_wstring(GetCurrentProcessId());
    Feed feed;
    feed.SetIdleSize(size);
    ReceiverOptions options;
    options.tailscale = MadeUpAnswer;
    options.loopback = true;
    options.port = port;
    auto receiver = std::make_unique<Receiver>(std::move(options), Machines(key), feed, [] {});
    feed.InUse(size); // As when an app has the camera open.
    for (const uint64_t end = GetTickCount64() + 10'000; receiver->Status().state != ReceiverStatus::State::Waiting; Sleep(10))
        if (GetTickCount64() > end) {
            std::fprintf(stderr, "it does not listen: %ls\n", receiver->Status().reason.c_str());
            return 1;
        }
    std::printf("ready %ux%u\n", size.width, size.height);
    std::fflush(stdout);

    std::vector<uint8_t> picture(Nv12Bytes(size));
    uint64_t nextCpu = 0, nextPicture = 0, answered = 0;
    for (const uint64_t end = GetTickCount64() + uint64_t(seconds) * 1000; GetTickCount64() < end;) {
        if (WaitForSingleObject(feed.PictureChanged(), 100) == WAIT_OBJECT_0) {
            const int64_t arrived = WallClock();
            const bool black = !feed.Picture(size, [&](const uint8_t* nv12) { std::copy_n(nv12, picture.size(), picture.begin()); });
            std::printf("frame %lld %llu %d\n", arrived, black ? 0 : TimeShown(picture.data(), size.width), black);
            if (const uint64_t tick = GetTickCount64(); !black && !folder.empty() && tick >= nextPicture) {
                nextPicture = tick + 5000;
                std::ofstream(folder + "\\" + std::to_string(arrived / 1000) + ".nv12", std::ios::binary)
                    .write(reinterpret_cast<const char*>(picture.data()), std::streamsize(picture.size()));
            }
        }
        if (const auto status = receiver->Status(); status.question && status.question != answered) {
            answered = status.question;
            receiver->Answer(answered, true);
        }
        if (const uint64_t tick = GetTickCount64(); tick >= nextCpu) {
            nextCpu = tick + 1000;
            std::printf("cpu %lld %.4f\n", WallClock(), SecondsUsed());
        }
        std::fflush(stdout);
    }
    for (const auto& line : StatusLines(receiver->Status())) std::fprintf(stderr, "at the end: %ls\n", line.c_str());
    receiver = nullptr;
    RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
    return 0;
}
}

int main(int count, char** words)
{
    const std::string way = count > 1 ? words[1] : "";
    const int port = count > 2 ? std::atoi(words[2]) : 0;
    int height = 720, seconds = 60;
    std::string folder;
    for (int i = 3; i + 1 < count; i += 2) {
        const std::string option = words[i];
        if (option == "--height") height = std::atoi(words[i + 1]);
        else if (option == "--seconds") seconds = std::atoi(words[i + 1]);
        else if (option == "--pictures") folder = words[i + 1];
    }
    if ((way != "send" && way != "receive") || port <= 0 || port > 65535) {
        std::printf("use: deskcam_unseen send|receive <port> [--height 1080] [--seconds n] [--pictures folder]\n");
        return 2;
    }
    winrt::init_apartment();
    winrt::check_hresult(MFStartup(MF_VERSION));
    try {
        if (way == "send") return Send(uint16_t(port), seconds);
        return Receive(uint16_t(port), height == 1080 ? Size{ 1920, 1080 } : Size{ 1280, 720 }, seconds, folder);
    } catch (const winrt::hresult_error& e) {
        std::fprintf(stderr, "%ls\n", e.message().c_str());
        return 1;
    }
}
