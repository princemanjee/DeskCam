// A small sender for the tests, by the rules of docs/protocol.md: it stands in for another machine.
// It draws its own moving picture, so it needs no screen, no window and no Mac.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <winsock2.h>
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

#include "core/feed_protocol.h"
#include "core/geometry.h"

#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace deskcam::testing {

// Quarters in red, green, blue and white, as in the end-to-end test, and a black bar that moves
// from left to right, 8 pixels for each frame.
std::vector<uint8_t> Drawing(Size size, uint64_t frame);

// H.264 from the encoder that is part of Windows. Needs MFStartup and COM.
class Encoder {
public:
    explicit Encoder(Size size);
    // The first frame, and only that one unless the encoder wants another, is a key frame.
    Bytes Encode(const std::vector<uint8_t>& nv12, uint64_t frame, bool& key);

private:
    const Size size_;
    winrt::com_ptr<IMFTransform> transform_;
    Bytes parameters_; // SPS and PPS of the first key frame, for one that comes without.
};

// One connection.
class Client {
public:
    explicit Client(const std::string& address, uint16_t port = kFeedPort);
    ~Client() { Close(); }
    Client(const Client&) = delete;

    bool Connected() const { return socket_ != INVALID_SOCKET; }
    void Send(const Bytes& bytes);
    // The next message, or nothing when none came in time or the connection ended (then Ended()).
    std::optional<Message> Next(DWORD ms = 0);
    bool Ended() const { return ended_; }
    bool CanSend() const; // The earlier bytes are on their way.
    void Finish();        // Nothing more will be sent; what comes back can still be read.
    void Close();         // Without CLOSE, as when a machine dies.
    void Reset();         // The same, but the other side hears it as an error.

private:
    SOCKET socket_ = INVALID_SOCKET;
    FeedReader reader_{ FeedReader::Side::Sender };
    Bytes received_;
    bool ended_ = false;
};

// Sends the drawing until `stop`, or until the receiver closes. Tells `say` what happens, a line each.
// Returns the reason of the receiver's CLOSE, 0 when it was stopped, -1 when the connection failed.
int SendDrawing(const std::string& address, uint16_t port, const std::atomic<bool>& stop, const std::function<void(const std::string&)>& say);

// While an event of this name exists, the stand-in for Tailscale answers as when Tailscale is not running.
inline constexpr wchar_t kNoTailscaleEvent[] = L"Local\\DeskCam-test-no-tailscale";

// How many TCP ports a process listens on, at any address.
int ListeningPorts(DWORD process);

}
