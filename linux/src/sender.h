// Sends the picture to one of the owner's machines: docs/protocol.md, the sender's side, with the timing of
// src/app/feed_sender.cpp. It is on as long as it exists, or until it switches itself off with a reason. One thread
// does all the work.
#pragma once
#include "core/bit_rate.h"
#include "core/feed_protocol.h"
#include "core/identity.h"
#include "h264.h"
#include "tailscale.h"

#include <QString>
#include <atomic>
#include <cstdint>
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

// What is sent. Used on the sender's thread only, and only while the other machine uses the picture.
class Pictures {
public:
    virtual ~Pictures() = default;
    // The newest picture in this size, tightly packed I420. False: it did not change, and i420 neither.
    virtual bool Next(Size size, std::vector<uint8_t>& i420) = 0;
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
    QString name;               // Of the other machine.
    Link link = Link::Unknown;  // While Connected.
    std::optional<Size> wanted; // The other machine uses the picture, in this size.
    QString reason;             // A sentence.
    bool operator==(const SenderStatus&) const = default;
};

// The line for the menu.
QString StatusLine(const SenderStatus& status);

struct SenderOptions {
    Tailscale tailscale;
    uint16_t port = kFeedPort;
    std::string address; // Only for tests: connect here, and not to the machine's address.
    // The time limits of the protocol, in milliseconds.
    int64_t connect = 10'000, answer = 15'000, silence = 6'000, ping = 2'000, goodbye = 1'000, recheck = 60'000;
    // A new link often starts relayed and turns direct in seconds, so the first look is early.
    int64_t firstRecheck = 5'000;
    std::vector<int64_t> retry{ 1'000, 2'000, 4'000, 8'000, 16'000, 30'000 };
};

class FeedSender {
public:
    // `changed` is called on the sender's thread whenever Status() became another.
    FeedSender(SenderOptions options, Peer to, std::unique_ptr<Pictures> pictures, std::function<void()> changed);
    ~FeedSender(); // Tells the other machine that it was switched off. Takes up to a second.
    FeedSender(const FeedSender&) = delete;
    FeedSender& operator=(const FeedSender&) = delete;

    SenderStatus Status() const;
    void Sleep(); // The computer is about to sleep. Returns when the other machine was told.
    void Wake();

private:
    using Time = int64_t; // Milliseconds, on a clock that never goes back.
    struct Connection {
        ~Connection();
        int socket = -1;
        std::string address;
        uint16_t port = 0;
        bool connected = false;
        bool greeted = false;  // HELLO was written: the identity was checked.
        bool answered = false; // Something came back.
        Time startedAt = 0, lastRead = 0, lastWrite = 0, recheckAt = 0;
        std::future<Checked> check;
        Link link = Link::Unknown;
        FeedReader reader{ FeedReader::Side::Sender };
        std::deque<Bytes> out;      // Waits for the socket.
        size_t written = 0;         // Of the first of them.
        uint64_t handedOver = 0;    // Bytes to the socket, in all.
        std::optional<Size> wanted; // The other side uses the picture, in this size.
        bool needsKey = true;
    };
    struct Load {
        uint64_t waiting = 0;   // Bytes that were written and that the other side does not have yet.
        uint64_t delivered = 0; // Bytes that it has.
        double roundTrip = 0;   // Seconds, when nothing else is in the way.
    };

    void Run();
    void Work(Time now);
    void Wait();
    void Connect(Time now);
    void Step(Time now);
    void FinishConnect(Time now);
    void FinishCheck(Time now);
    void StartCheck();
    void Read(Time now);
    void Handle(const Message& m);
    void Closed(uint16_t reason);
    void Lost();
    void KeepTime(Time now);
    void Write(Bytes message);
    void Flush();
    Load LoadOf() const;
    void Picture();
    void Prepare(Size size);
    void EncoderFailed();
    void Goodbye(CloseReason reason);
    void Leave();
    void Retry(const QString& why);
    void SwitchOff(const QString& why);
    void Tell();
    void WakeUp();
    void Do(std::function<void()> work);

    const SenderOptions options_;
    const Peer to_;
    const QString name_;
    const std::unique_ptr<Pictures> pictures_;
    const std::function<void()> changed_;
    const int wake_; // An eventfd: written by finished checks and the other threads.
    std::atomic<bool> stop_ = false;

    // Used by the sender's thread only.
    SenderStatus now_;
    std::unique_ptr<Connection> link_;
    std::vector<std::future<Checked>> leftover_; // Checks of connections that are gone.
    bool wasWelcome_ = false; // From then on a lost connection is tried again.
    bool asleep_ = false;
    size_t failures_ = 0;     // Attempts since it was last let in.
    Time connectAt_ = 0;
    std::vector<uint8_t> i420_, received_;
    std::unique_ptr<H264Encoder> encoder_;
    int encoderFailures_ = 0;
    int repeats_ = 0;
    Size lastSize_{ 1280, 720 };
    int64_t lastTime_ = 0, dueAt_ = 0; // Microseconds
    BitRate rate_{ BitRate::Rules::BackSoon };

    mutable std::mutex lock_; // For these two.
    SenderStatus status_;
    std::vector<std::function<void()>> todo_; // From the other threads.
    std::thread thread_; // Last: it uses all of the above.
};

}
