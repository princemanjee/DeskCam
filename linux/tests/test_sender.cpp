// deskcam_test_sender: sends a moving test picture, so that receiving can be tried without a second machine. It sends
// to `deskcam --test-copy` on this computer only.
//
//   deskcam_test_sender                      until it is ended
//   deskcam_test_sender --seconds 10         for 10 seconds; then it says that it stops
//   deskcam_test_sender --file sample.bin    sends these bytes instead, and shows what comes back
//
// Ctrl+C ends it at once, without CLOSE, like a machine that dies.
//
// `status` and `whois` make it answer as the tailscale command would, for the test copy of DeskCam: that one listens on
// 127.0.0.1 only, which Tailscale knows nothing about. Whoever connects there is "test-sender", and whoever listens is
// "test-receiver".
#include "sender.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <thread>
#include <unistd.h>

using namespace deskcam;
using namespace deskcam::testing;

namespace {
constexpr char kHere[] = "127.0.0.1";

int StandInForTailscale(const std::string& question, const std::string& remote)
{
    if (!access(NoTailscaleFile().c_str(), F_OK)) return 1;
    if (question == "status") {
        const char* const path = std::getenv("DESKCAM_TEST_RELAYED") ? "" : "127.0.0.1:41641";
        std::printf(R"({"BackendState":"Running","Self":{"ID":"nTESTCOMPUTER","UserID":1,"TailscaleIPs":["100.64.0.1"]},"Peer":{)"
                    R"("nodekey:0":{"ID":"nTESTSENDER","CurAddr":"%s","Relay":"test"},)"
                    R"("nodekey:1":{"ID":"nTESTRECEIVER","UserID":1,"OS":"linux","DNSName":"test-receiver.example.ts.net.",)"
                    R"("TailscaleIPs":["100.64.0.2"],"Online":true,"CurAddr":"%s","Relay":"test"},)"
                    R"("nodekey:2":{"ID":"nTESTMAC","UserID":1,"OS":"macOS","DNSName":"test-mac.example.ts.net.","TailscaleIPs":["100.64.0.3"],"Online":false},)"
                    R"("nodekey:3":{"ID":"nTESTPHONE","UserID":1,"OS":"iOS","DNSName":"test-phone.example.ts.net.","TailscaleIPs":["100.64.0.4"],"Online":true},)"
                    R"("nodekey:4":{"ID":"nTESTOTHER","UserID":2,"OS":"windows","DNSName":"not-mine.example.ts.net.","TailscaleIPs":["100.64.0.5"],"Online":true}}})",
            path, path);
        return 0;
    }
    const std::string address = remote.substr(0, remote.find(':')), port = remote.substr(remote.find(':') + 1);
    if (address != kHere) return 1;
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

int SendFile(const std::string& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        Say("cannot read " + file);
        return 2;
    }
    const std::string text{ std::istreambuf_iterator<char>(in), {} };
    Client client(kHere);
    if (!client.Connected()) {
        Say("refused: nobody listens");
        return 1;
    }
    // First the HELLO alone: frames may only follow when the camera is asked for.
    const Bytes all(text.begin(), text.end());
    const auto hello = ptrdiff_t(std::min<size_t>(all.size(), 16));
    client.Send({ all.begin(), all.begin() + hello });
    bool rest = false;
    for (const int64_t end = Milliseconds() + 8000; Milliseconds() < end && !client.Ended();) {
        const auto m = client.Next(1000);
        if (!m) continue;
        if (m->type == MessageType::Wait) Say("the owner is asked");
        if (m->type == MessageType::Welcome) Say("let in");
        if (m->type == MessageType::Camera) Say(m->flag ? "camera in use" : "camera not in use");
        if (m->type == MessageType::Camera && !rest) {
            rest = true;
            client.Send({ all.begin() + hello, all.end() });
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
    const std::string first = count > 1 ? words[1] : "", second = count > 2 ? words[2] : "";
    if (first == "status" || first == "whois") return StandInForTailscale(first, words[count - 1]);
    if (first == "--file" && count == 3) return SendFile(second);
    const int seconds = first == "--seconds" && count == 3 ? std::atoi(second.c_str()) : 0;
    if (count > 1 && seconds <= 0) {
        Say("use: deskcam_test_sender [--seconds n | --file sample.bin]");
        return 2;
    }
    std::atomic<bool> stop = false;
    if (seconds)
        std::thread([&stop, seconds] {
            std::this_thread::sleep_for(std::chrono::seconds(seconds));
            stop = true;
        }).detach();
    return SendDrawing(kHere, kFeedPort, stop, Say) ? 1 : 0;
}
