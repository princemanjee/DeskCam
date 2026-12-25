// Receives the picture of another machine of the same owner: docs/protocol.md, the receiver's side, with the timing of
// src/app/receiver.cpp. It listens as long as it exists. One thread does all the network work.
#pragma once
#include "core/feed_protocol.h"
#include "core/identity.h"
#include "engine.h"
#include "h264.h"
#include "machines.h"
#include "tailscale.h"

#include <QString>
#include <QStringList>
#include <atomic>
#include <functional>
#include <future>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace deskcam {

struct ReceiverStatus {
    enum class State {
        Starting,
        Off,       // Cannot listen; `reason` says why.
        Waiting,   // Listening, nobody is connected.
        Asking,    // `name` wants to send, and the owner is asked.
        Connected, // `name` may send.
    };
    State state = State::Starting;
    QString name;
    uint64_t question = 0;     // While Asking: what Answer needs. Another number for every question.
    Link link = Link::Unknown; // While Connected.
    bool inUse = false;        // Somebody looks at the picture: an app, or the user at the window.
    QString reason;            // Why there is no picture: a sentence, empty when nothing went wrong.
    bool operator==(const ReceiverStatus&) const = default;
};

// The one or two lines for the menu.
QStringList StatusLines(const ReceiverStatus& status);

// Whether this computer has that address now.
bool HasAddress(const std::string& ipv4);

struct ReceiverOptions {
    Tailscale tailscale;
    uint16_t port = kFeedPort;
    // Only for tests: once Tailscale has given its address, listens on 127.0.0.1 in place of it, which no
    // other machine can reach.
    bool loopback = false;
    std::function<bool(const std::string&)> hasAddress = HasAddress; // Tests take the address away here.
    // The time limits of the protocol, in milliseconds.
    int64_t hello = 10'000, approval = 120'000, ping = 2'000, silence = 6'000, recheck = 60'000;
    // A new link often starts relayed and turns direct in seconds, so the first look is early.
    int64_t firstRecheck = 5'000;
};

// What the camera wants now.
struct CameraUse {
    Size size{ 1280, 720 };
    bool inUse = false;
    bool operator==(const CameraUse&) const = default;
};

class Receiver {
public:
    // Both are called on the receiver's thread. `show` gets every picture, and nothing for black. `changed` is called
    // whenever Status() became another.
    Receiver(ReceiverOptions options, Machines machines, std::function<void(std::shared_ptr<const Finished>)> show,
             std::function<void()> changed);
    ~Receiver(); // Tells the sender that it was switched off. Takes up to a second.
    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;

    ReceiverStatus Status() const;
    void SetCamera(CameraUse camera);
    void Answer(uint64_t question, bool allow);
    void Forget(const std::string& id); // Removes an approved machine; if it is connected, it is closed.
    void Sleep();                       // The computer is about to sleep. Returns when the sender was told.
    void Wake();

private:
    using Time = int64_t; // Milliseconds, on a clock that never goes back.
    enum class Stage { Checking, Hello, Asking, Live, Closing };
    struct Connection {
        ~Connection();
        int socket = -1;
        std::string address;
        uint16_t port = 0;
        Stage stage = Stage::Checking;
        bool gone = false; // To be removed.
        Time connectedAt = 0, askedAt = 0, lastRead = 0, lastWrite = 0, recheckAt = 0, closingUntil = 0;
        std::future<Checked> check;
        Checked who;
        FeedReader reader{ FeedReader::Side::Receiver };
        uint64_t question = 0;
        std::optional<CameraUse> sentCamera;
        std::unique_ptr<H264Decoder> decoder;
        bool waitForKey = true; // Drop frames until a key frame in the wanted size.
        bool askForKey = false; // KEY is to be sent.
        Time keyAskedAt = 0;
        int failures = 0;       // Decoding errors since the last good picture.
        int withoutPicture = 0; // Frames since the decoder last gave one.
    };

    void Run();
    void Wait();
    void Work(Time now);
    void Listen(Time now);
    void StopListening(const QString& why);
    void Accept(Time now);
    void Step(Connection& c, Time now);
    void FinishCheck(Connection& c, Time now);
    void Read(Connection& c, Time now);
    void Handle(Connection& c, const Message& m, Time now);
    void Frame(Connection& c, const Message& m, Time now);
    void Admit(Connection& c, Time now);
    void KeepTime(Connection& c, Time now);
    void Send(Connection& c, const Bytes& message, Time now);
    void Close(Connection& c, CloseReason reason, const QString& why, Time now);
    void Drop(Connection& c, const QString& why); // Without a word to the other side.
    void Ended(Connection& c, const QString& why);
    void CloseAll(CloseReason reason, const QString& why, Time now);
    std::future<Checked> StartCheck(const Connection& c);
    Connection* Current();
    CameraUse Camera() const;
    void Tell();
    void WakeUp();
    void Do(std::function<void(Time now)> work);

    const ReceiverOptions options_;
    const Machines machines_;
    const std::function<void(std::shared_ptr<const Finished>)> show_;
    const std::function<void()> changed_;
    const int wake_; // An eventfd: written by finished checks and the other threads.
    std::atomic<bool> stop_ = false;

    // Used by the receiver's thread only.
    int listener_ = -1;
    std::string ownAddress_;
    std::future<std::string> lookup_;
    Time lookAt_ = 0;       // When to look for an address, or whether it is still there.
    bool acceptLater_ = false; // Out of file handles, or the like: not again before the next look at the clock.
    std::list<Connection> connections_;
    std::vector<std::future<Checked>> leftover_; // Checks of connections that are gone.
    std::set<std::string> refused_;              // Not asked about again until the next Receiver.
    uint64_t questions_ = 0;
    QString offReason_, reason_;
    bool reasonOfStranger_ = false;
    std::vector<uint8_t> received_;

    mutable std::mutex lock_; // For these three.
    ReceiverStatus status_;
    CameraUse camera_;
    std::vector<std::function<void(Time now)>> todo_; // From the other threads.
    std::thread thread_; // Last: it uses all of the above.
};

}
