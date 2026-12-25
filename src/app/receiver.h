// Receives the picture of another machine of the same owner: docs/protocol.md, the receiver's side.
// It listens as long as it exists. One thread does all the network work.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <winsock2.h>
#include <windows.h>

#include "app/feed.h"
#include "app/h264_decoder.h"
#include "app/machines.h"
#include "app/tailscale.h"
#include "core/feed_protocol.h"
#include "core/identity.h"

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
    std::wstring name;
    uint64_t question = 0;     // While Asking: what Answer needs. Another number for every question.
    Link link = Link::Unknown; // While Connected.
    bool inUse = false;        // An app uses the camera.
    std::wstring reason;       // Why there is no picture: a sentence, empty when nothing went wrong.
    bool operator==(const ReceiverStatus&) const = default;
};

// The one or two lines for the menu.
std::vector<std::wstring> StatusLines(const ReceiverStatus& status);

// Text that came from elsewhere, fit for one line of a menu or a question.
std::wstring ShownName(const std::string& utf8);

// Whether this PC has that address now.
bool HasAddress(const std::string& ipv4);

struct ReceiverOptions {
    Tailscale tailscale;
    uint16_t port = kFeedPort;
    // Only for tests: once Tailscale has given its address, listens on 127.0.0.1 in place of it, which no
    // other machine can reach.
    bool loopback = false;
    std::function<bool(const std::string&)> hasAddress = HasAddress; // Tests take the address away here.
    // The time limits of the protocol, in milliseconds.
    uint32_t hello = 10'000, approval = 120'000, ping = 2'000, silence = 6'000, recheck = 60'000;
    // A new link often starts relayed and turns direct in seconds, so the first look is early.
    uint32_t firstRecheck = 5'000;
};

class Receiver {
public:
    // `changed` is called on the receiver's thread whenever Status() became another.
    Receiver(ReceiverOptions options, Machines machines, Feed& feed, std::function<void()> changed);
    ~Receiver(); // Tells the sender that it was switched off. Takes up to a second.

    ReceiverStatus Status() const;
    void Answer(uint64_t question, bool allow);
    void Forget(const std::string& id); // Removes an approved machine; if it is connected, it is closed.
    void Sleep();                       // The computer is about to sleep. Returns when the sender was told.
    void Wake();

private:
    struct Checked {
        Identity who;
        Link link = Link::Unknown;
    };
    enum class Stage { Checking, Hello, Asking, Live, Closing };
    struct Connection {
        ~Connection() { closesocket(socket); }
        SOCKET socket = INVALID_SOCKET;
        std::string address;
        uint16_t port = 0;
        Stage stage = Stage::Checking;
        bool gone = false; // To be removed.
        uint64_t connectedAt = 0, askedAt = 0, lastRead = 0, lastWrite = 0, recheckAt = 0, closingUntil = 0;
        std::future<Checked> check;
        Checked who;
        FeedReader reader{ FeedReader::Side::Receiver };
        uint64_t question = 0;
        std::optional<CameraUse> sentCamera;
        std::unique_ptr<H264Decoder> decoder;
        bool waitForKey = true;  // Drop frames until a key frame in the wanted size.
        bool askForKey = false;  // KEY is to be sent.
        uint64_t keyAskedAt = 0;
        int failures = 0;        // Decoding errors since the last good picture.
        int withoutPicture = 0;  // Frames since the decoder last gave one.
    };

    void Run(std::stop_token stop);
    void Work(uint64_t now);
    void Listen(uint64_t now);
    void StopListening(std::wstring why);
    void Accept(uint64_t now);
    void Step(Connection& c, uint64_t now);
    void FinishCheck(Connection& c, uint64_t now);
    void Read(Connection& c, uint64_t now);
    void Handle(Connection& c, const Message& m, uint64_t now);
    void Frame(Connection& c, const Message& m, uint64_t now);
    void TakePicture(Connection& c, const Message* frame, uint64_t now);
    void Admit(Connection& c, uint64_t now);
    void KeepTime(Connection& c, uint64_t now);
    void Send(Connection& c, const Bytes& message, uint64_t now);
    void Close(Connection& c, CloseReason reason, std::wstring why, uint64_t now);
    void Drop(Connection& c, std::wstring why); // Without a word to the other side.
    void Ended(Connection& c, std::wstring why);
    void CloseAll(CloseReason reason, const std::wstring& why, uint64_t now);
    std::future<Checked> StartCheck(const Connection& c);
    std::optional<Json> Ask(const std::wstring& arguments) const;
    Connection* Current();
    void Tell();

    const ReceiverOptions options_;
    const Machines machines_;
    Feed& feed_;
    const std::function<void()> changed_;
    const winrt::handle wake_;   // Set by sockets, finished checks and the other threads; resets itself.
    const winrt::handle cancel_; // Set at the end, for commands that still run.

    // Used by the receiver's thread only.
    SOCKET listener_ = INVALID_SOCKET;
    std::string ownAddress_;
    std::future<std::string> lookup_;
    uint64_t lookAt_ = 0;        // When to look for an address, or whether it is still there.
    std::list<Connection> connections_;
    std::vector<std::future<Checked>> leftover_; // Checks of connections that are gone.
    std::set<std::string> refused_;              // Not asked about again until the next Receiver.
    uint64_t questions_ = 0;
    std::wstring offReason_, reason_;
    bool reasonOfStranger_ = false;
    std::vector<uint8_t> nv12_, received_;

    mutable std::mutex lock_;
    ReceiverStatus status_;
    std::vector<std::function<void(uint64_t now)>> todo_; // From the other threads.
    std::jthread thread_; // Last: it uses all of the above.

    void Do(std::function<void(uint64_t now)> work);
};

}
