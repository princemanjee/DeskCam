// Sends the picture to one of the owner's machines: docs/protocol.md, the sender's side. It is on as long as it
// exists, or until it switches itself off with a reason. One thread does all the work.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <winsock2.h>
#include <windows.h>

#include "app/h264_encoder.h"
#include "app/tailscale.h"
#include "core/bit_rate.h"
#include "core/feed_protocol.h"
#include "core/identity.h"

#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace deskcam {

// What is sent. Used on the sender's thread only, and only while the other side uses the picture.
class Pictures {
public:
    virtual ~Pictures() = default;
    // The newest picture in this size, tightly packed NV12. False: it did not change, and nv12 neither.
    virtual bool Next(Size size, std::vector<uint8_t>& nv12) = 0;
    // Nobody looks: let go of everything.
    virtual void Rest() = 0;
};

struct SenderStatus {
    enum class State {
        Connecting,
        Asking,    // The owner is asked on the other machine.
        Connected,
        Retrying,  // It tries again by itself; `reason` says why.
        Off,       // It gave up; `reason` says why.
    };
    State state = State::Connecting;
    std::wstring name;         // Of the other machine.
    Link link = Link::Unknown; // While Connected.
    bool inUse = false;        // The other machine uses the picture.
    std::wstring reason;       // A sentence.
    bool operator==(const SenderStatus&) const = default;
};

// The line for the menu.
std::wstring StatusLine(const SenderStatus& status);

struct SenderOptions {
    Tailscale tailscale;
    uint16_t port = kFeedPort;
    std::string address; // Only for tests: connect here, and not to the machine's address.
    H264Encoder::Kind encoder = H264Encoder::Kind::Any;
    // The time limits of the protocol, in milliseconds.
    uint32_t connect = 10'000, answer = 15'000, silence = 6'000, ping = 2'000, goodbye = 1'000, recheck = 60'000;
    // A new link often starts relayed and turns direct in seconds, so the first look is early.
    uint32_t firstRecheck = 5'000;
    std::vector<uint32_t> retry{ 1'000, 2'000, 4'000, 8'000, 16'000, 30'000 };
};

class FeedSender {
public:
    // `changed` is called on the sender's thread whenever Status() became another.
    FeedSender(SenderOptions options, Peer to, std::unique_ptr<Pictures> pictures, std::function<void()> changed);
    ~FeedSender(); // Tells the other machine that it was switched off. Takes up to a second.

    SenderStatus Status() const;
    void Sleep(); // The computer is about to sleep. Returns when the other machine was told.
    void Wake();

private:
    struct Connection {
        ~Connection() { closesocket(socket); }
        SOCKET socket = INVALID_SOCKET;
        std::string address;
        uint16_t port = 0;
        bool connected = false;
        bool greeted = false;  // HELLO was written: the identity was checked.
        bool answered = false; // Something came back.
        uint64_t startedAt = 0, lastRead = 0, lastWrite = 0, recheckAt = 0;
        std::future<Checked> check;
        Link link = Link::Unknown;
        FeedReader reader{ FeedReader::Side::Sender };
        std::deque<Bytes> out;    // Waits for the socket.
        size_t written = 0;       // Of the first of them.
        uint64_t handedOver = 0;  // Bytes to the socket, in all.
        bool countsTwice = false; // Windows counts bytes again that it had to send again.
        uint64_t ahead = 0;       // Bytes by which its count of what it sent is ahead of what it was given, at least.
        uint64_t delivered = 0;   // Bytes that the other side had when the last picture was due.
        std::optional<Size> wanted; // The other side uses the picture, in this size.
        bool needsKey = true;
    };
    struct Load {
        uint64_t waiting = 0;   // Bytes that were written and that the other side does not have yet.
        uint64_t delivered = 0; // Bytes that it has.
        double roundTrip = 0;   // Seconds, when nothing else is in the way.
    };

    void Run(std::stop_token stop);
    void Work(uint64_t now);
    void Wait();
    void Connect(uint64_t now);
    void Step(uint64_t now);
    void FinishConnect(uint64_t now);
    void FinishCheck(uint64_t now);
    void StartCheck();
    void Read(uint64_t now);
    void Handle(const Message& m);
    void Closed(uint16_t reason);
    void Lost();
    void KeepTime(uint64_t now);
    void Write(Bytes message);
    void Flush();
    Load LoadOf();
    void Picture();
    void Prepare(Size size);
    void EncoderFailed();
    void Goodbye(CloseReason reason);
    void Leave();
    void Retry(std::wstring why);
    void SwitchOff(std::wstring why);
    void Tell();
    void Do(std::function<void()> work);

    const SenderOptions options_;
    const Peer to_;
    const std::wstring name_;
    const std::unique_ptr<Pictures> pictures_;
    const std::function<void()> changed_;
    const winrt::handle wake_;   // Set by the socket, finished checks and the other threads; resets itself.
    const winrt::handle cancel_; // Set at the end, for commands that still run.
    const winrt::handle timer_;  // The next picture is due.

    // Used by the sender's thread only.
    SenderStatus now_;
    std::unique_ptr<Connection> link_;
    std::vector<std::future<Checked>> leftover_; // Checks of connections that are gone.
    bool wasWelcome_ = false; // From then on a lost connection is tried again.
    bool asleep_ = false;
    size_t failures_ = 0;     // Attempts since it was last let in.
    uint64_t connectAt_ = 0;
    std::vector<uint8_t> nv12_, received_;
    std::unique_ptr<H264Encoder> encoder_;
    H264Encoder::Kind kind_ = options_.encoder; // Software after a failure.
    int encoderFailures_ = 0;
    int repeats_ = 0;
    Size lastSize_{ 1280, 720 };
    uint64_t lastTime_ = 0, dueAt_ = 0; // Microseconds
    BitRate rate_{ BitRate::Rules::BackSoon };
    bool rulesOfBefore_ = false; // The encoder keeps to the bit rate by itself, so rate_ has the rules of before.

    mutable std::mutex lock_;
    SenderStatus status_;
    std::vector<std::function<void()>> todo_; // From the other threads.
    std::jthread thread_; // Last: it uses all of the above.
};

}
