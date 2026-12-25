// A small sender for the tests, by the rules of docs/protocol.md: it stands in for another machine. As tests/sender.h
// for Windows, with OpenH264.
#pragma once
#include "core/feed_protocol.h"
#include "core/geometry.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ISVCEncoder;

namespace deskcam::testing {

inline constexpr uint32_t kBarWidth = 64, kBarStep = 8;

// Quarters in red, green, blue and white, and a black bar that moves from left to right, 8 pixels for each frame. I420.
std::vector<uint8_t> Drawing(Size size, uint64_t frame);

enum class Profile { Baseline = 66, Main = 77, High = 100 };

class Encoder {
public:
    // OpenH264 holds back the pictures of Main and High when it decodes them. The apps on Windows and the Mac send those.
    explicit Encoder(Size size, Profile profile = Profile::High);
    // The first frame, and only that one, is a key frame.
    Bytes Encode(const std::vector<uint8_t>& i420, uint64_t frame, bool& key);

private:
    struct End {
        void operator()(ISVCEncoder* encoder) const;
    };
    const Size size_;
    std::unique_ptr<ISVCEncoder, End> encoder_;
};

// One connection.
class Client {
public:
    explicit Client(const std::string& address, uint16_t port = kFeedPort);
    ~Client() { Close(); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    bool Connected() const { return socket_ >= 0; }
    void Send(const Bytes& bytes);
    // The next message, or nothing when none came in time or the connection ended (then Ended()).
    std::optional<Message> Next(int64_t ms = 0);
    bool Ended() const { return ended_; }
    bool CanSend() const; // The earlier bytes are on their way.
    void Finish();        // Nothing more will be sent; what comes back can still be read.
    void Close();         // Without CLOSE, as when a machine dies.
    void Reset();         // The same, but the other side hears it as an error.

private:
    int socket_ = -1;
    FeedReader reader_{ FeedReader::Side::Sender };
    Bytes received_;
    bool ended_ = false;
};

int64_t Milliseconds(); // On a clock that never goes back.

// Sends the drawing until `stop`, or until the receiver closes. Tells `say` what happens, a line each.
// Returns the reason of the receiver's CLOSE, 0 when it was stopped, -1 when the connection failed.
int SendDrawing(const std::string& address, uint16_t port, const std::atomic<bool>& stop, const std::function<void(const std::string&)>& say);

// While this file exists, the stand-in for Tailscale answers as when Tailscale is not running.
std::string NoTailscaleFile();

}
