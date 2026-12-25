// deskcam_test_sender: sends a moving test picture, so that receiving can be tried without a Mac.
//
//   deskcam_test_sender                      to `DeskCam.exe --test-copy` on this PC
//   deskcam_test_sender --seconds 10         the same, for 10 seconds; then it says that it stops
//   deskcam_test_sender --file sample.bin    sends these bytes instead, and shows what comes back
//   deskcam_test_sender --to 100.x.y.z       from another machine of yours, over Tailscale, to a real DeskCam
//
// Ctrl+C ends it at once, without CLOSE, like a machine that dies.
//
// `status` and `whois` make it answer as the tailscale command would, for the test copy of DeskCam: that one
// sends and receives on 127.0.0.1 only, which Tailscale knows nothing about. Whoever connects there is
// "test-sender", and whoever listens is "test-receiver".
#include "sender.h"

#include "app/tailscale.h"
#include "core/identity.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <thread>

using namespace deskcam;
using namespace deskcam::testing;

namespace {
int StandInForTailscale(const std::string& question, const std::string& remote)
{
    if (const winrt::handle off{ OpenEventW(SYNCHRONIZE, FALSE, kNoTailscaleEvent) }) return 1;
    if (question == "status") {
        const bool relayed = GetEnvironmentVariableW(L"DESKCAM_TEST_RELAYED", nullptr, 0) != 0;
        const char* path = relayed ? "" : "127.0.0.1:41641";
        std::printf(R"({"BackendState":"Running","Self":{"ID":"nTESTPC","UserID":1,"TailscaleIPs":["100.64.0.1"]},"Peer":{)"
                    R"("nodekey:0":{"ID":"nTESTSENDER","CurAddr":"%s","Relay":"test"},)"
                    R"("nodekey:1":{"ID":"nTESTRECEIVER","UserID":1,"OS":"windows","DNSName":"test-receiver.example.ts.net.",)"
                    R"("TailscaleIPs":["100.64.0.2"],"Online":true,"CurAddr":"%s","Relay":"test"},)"
                    R"("nodekey:2":{"ID":"nTESTMAC","UserID":1,"OS":"macOS","DNSName":"test-mac.example.ts.net.","TailscaleIPs":["100.64.0.3"],"Online":false},)"
                    R"("nodekey:3":{"ID":"nTESTPHONE","UserID":1,"OS":"iOS","DNSName":"test-phone.example.ts.net.","TailscaleIPs":["100.64.0.4"],"Online":true},)"
                    R"("nodekey:4":{"ID":"nTESTOTHER","UserID":2,"OS":"windows","DNSName":"not-mine.example.ts.net.","TailscaleIPs":["100.64.0.5"],"Online":true},)"
                    R"("nodekey:5":{"ID":"nTESTLINUX","UserID":1,"OS":"linux","DNSName":"test-linux.example.ts.net.","TailscaleIPs":["100.64.0.6"],"Online":true},)"
                    R"("nodekey:6":{"ID":"nTESTOTHERLINUX","UserID":2,"OS":"linux","DNSName":"not-my-linux.example.ts.net.","TailscaleIPs":["100.64.0.7"],"Online":true}}})",
            path, path);
        return 0;
    }
    const std::string address = remote.substr(0, remote.find(':')), port = remote.substr(remote.find(':') + 1);
    if (address != "127.0.0.1") return 1;
    // The two test copies listen on these ports; whoever has another one has connected to them.
    const bool listens = port == "47653" || port == "47654";
    std::printf(R"({"Node":{"StableID":"%s","User":1,"Addresses":["127.0.0.1/32"],"ComputedName":"%s"},"UserProfile":{"ID":1}})",
        listens ? "nTESTRECEIVER" : "nTESTSENDER", listens ? "test-receiver" : "test-sender");
    return 0;
}

void Say(const std::string& line)
{
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

// A sender checks too who it talks to, before it writes a byte.
bool IsMine(const std::string& address)
{
    if (address == "127.0.0.1") return true;
    if (!IsTailscaleAddress(address)) {
        Say("only 127.0.0.1 and Tailscale addresses (100.64.0.0/10) are allowed");
        return false;
    }
    const auto ask = TailscaleCommand(TailscalePath());
    const winrt::handle never{ CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    const std::wstring wide(address.begin(), address.end());
    const auto status = ask(L"status --json", never.get());
    const auto whois = ask(L"whois --json --proto tcp " + wide + L":" + std::to_wstring(kFeedPort), never.get());
    const Identity who = Identify(address, Json::Parse(status.value_or("")).value_or(Json{}), Json::Parse(whois.value_or("")).value_or(Json{}));
    Say(who ? "that is " + who.name : "refused: " + who.refusal);
    return bool(who);
}

int SendFile(const std::string& address, const std::string& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        Say("cannot read " + file);
        return 2;
    }
    const std::string text{ std::istreambuf_iterator<char>(in), {} };
    Client client(address);
    if (!client.Connected()) {
        Say("refused: nobody listens");
        return 1;
    }
    // First the HELLO alone: frames may only follow when the camera is asked for.
    const Bytes all(text.begin(), text.end());
    const size_t hello = std::min<size_t>(all.size(), 16);
    client.Send({ all.begin(), all.begin() + ptrdiff_t(hello) });
    bool rest = false;
    for (const uint64_t end = GetTickCount64() + 8000; GetTickCount64() < end && !client.Ended();) {
        const auto m = client.Next(1000);
        if (!m) continue;
        if (m->type == MessageType::Wait) Say("the owner is asked");
        if (m->type == MessageType::Welcome) Say("let in");
        if (m->type == MessageType::Camera) Say(m->flag ? "camera in use" : "camera not in use");
        if (m->type == MessageType::Camera && !rest) {
            rest = true;
            client.Send({ all.begin() + ptrdiff_t(hello), all.end() });
            client.Finish();
            Say("sent the rest of the file");
        }
        if (m->type == MessageType::Close) {
            Say("closed by the receiver, reason " + std::to_string(m->reason));
            return 0;
        }
    }
    Say(client.Ended() ? "closed without a word" : "still connected after 8 seconds");
    return client.Ended() ? 0 : 3;
}
}

int main(int count, char** words)
{
    const std::string first = count > 1 ? words[1] : "";
    if (first == "status" || first == "whois") return StandInForTailscale(first, words[count - 1]);

    std::string to = "127.0.0.1", file;
    int seconds = 0;
    for (int i = 1; i < count; ++i) {
        const std::string option = words[i], value = i + 1 < count ? words[i + 1] : "";
        if (option == "--to") to = value;
        else if (option == "--file") file = value;
        else if (option == "--seconds") seconds = std::atoi(value.c_str());
        if ((option != "--to" && option != "--file" && option != "--seconds") || value.empty()) {
            Say("use: deskcam_test_sender [--to address] [--seconds n] [--file sample.bin]");
            return 2;
        }
        ++i;
    }
    if (!IsMine(to)) return 1;
    if (!file.empty()) return SendFile(to, file);

    winrt::init_apartment();
    winrt::check_hresult(MFStartup(MF_VERSION));
    std::atomic<bool> stop = false;
    std::jthread clock([&](std::stop_token ended) {
        for (const uint64_t end = GetTickCount64() + uint64_t(seconds) * 1000; seconds && !ended.stop_requested() && !stop; Sleep(50))
            if (GetTickCount64() >= end) stop = true;
    });
    return SendDrawing(to, kFeedPort, stop, Say) == 0 ? 0 : 1;
}
