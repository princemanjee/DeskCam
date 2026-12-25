#include "receiver.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <system_error>
#include <unistd.h>

namespace deskcam {

namespace {
constexpr int kTickMs = 250;              // How often to look at the clock when nothing happens.
constexpr int64_t kAddressEveryMs = 3000; // How often to look for our address, or whether it is still there.
constexpr int64_t kDrainMs = 1000;        // After CLOSE.
constexpr int64_t kKeyEveryMs = 1000;
constexpr size_t kMaxConnections = 8;     // All but one are strangers or late.
constexpr size_t kReadAtOnce = 64 * 1024;
constexpr int kReadsInARow = 64;
constexpr int kMaxFailures = 3;
constexpr int kMaxWithoutPicture = 10; // Frames that give neither a picture nor an error: a failure too.

int64_t Now()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

template <class T> bool IsReady(const std::future<T>& f)
{
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

QString WhyRefused(const std::string& refusal)
{
    if (refusal == "tailscale-off") return QStringLiteral("Tailscale did not answer, so a connection was refused.");
    if (refusal == "self-tagged")
        return QStringLiteral("This computer has a Tailscale tag, so it belongs to no user and refuses every connection.");
    if (refusal == "this-machine") return QStringLiteral("A connection from this computer itself was refused.");
    if (refusal == "tagged") return QStringLiteral("A connection was refused: that machine has a Tailscale tag.");
    if (refusal == "shared") return QStringLiteral("A connection was refused: that machine is shared by somebody else.");
    if (refusal == "other-user") return QStringLiteral("A connection was refused: that machine is of another Tailscale user.");
    return QStringLiteral("A connection was refused: Tailscale does not know who it is.");
}

QString WhySenderClosed(uint16_t reason, const QString& name)
{
    switch (CloseReason(reason)) {
    case CloseReason::SwitchedOff: return name + QStringLiteral(" stopped sending.");
    case CloseReason::OtherVersion: return name + QStringLiteral(" has another version of DeskCam.");
    case CloseReason::BadMessage: return name + QStringLiteral(" did not understand this computer.");
    case CloseReason::Silent: return name + QStringLiteral(" heard nothing from this computer for too long.");
    case CloseReason::Codec: return name + QStringLiteral(" could not encode its picture.");
    case CloseReason::Sleep: return name + QStringLiteral(" went to sleep.");
    default: return name + QStringLiteral(" ended the connection (reason %1).").arg(reason);
    }
}

QString Lost(const QString& name) { return QStringLiteral("The connection to ") + name + QStringLiteral(" was lost."); }

const QString kNoTailscale = QStringLiteral("Tailscale is not running or not connected.");
}

bool HasAddress(const std::string& ipv4)
{
    in_addr wanted{};
    inet_pton(AF_INET, ipv4.c_str(), &wanted);
    ifaddrs* all = nullptr;
    if (getifaddrs(&all)) return true; // Not known, and the identity check still guards.
    bool found = false;
    for (const ifaddrs* a = all; a && !found; a = a->ifa_next)
        found = a->ifa_addr && a->ifa_addr->sa_family == AF_INET
            && reinterpret_cast<const sockaddr_in*>(a->ifa_addr)->sin_addr.s_addr == wanted.s_addr;
    freeifaddrs(all);
    return found;
}

QStringList StatusLines(const ReceiverStatus& s)
{
    using enum ReceiverStatus::State;
    QStringList lines;
    switch (s.state) {
    case Starting: lines << QStringLiteral("Starting to receive"); break;
    case Off: lines << QStringLiteral("Cannot receive now"); break;
    case Waiting: lines << QStringLiteral("Waiting for one of your machines"); break;
    case Asking: lines << s.name + QStringLiteral(" asks to send its picture"); break;
    case Connected:
        lines << (s.inUse ? QStringLiteral("Receiving from ") : QStringLiteral("Connected to ")) + s.name
                + (s.link == Link::Direct        ? QStringLiteral(" (direct)")
                       : s.link == Link::Relayed ? QStringLiteral(" (relayed, slower)")
                                                 : QString());
        if (!s.inUse) lines << QStringLiteral("No app uses the camera, and the window is not shown");
        break;
    }
    if (!s.reason.isEmpty() && s.state != Connected) lines << QStringLiteral("Black: ") + s.reason;
    return lines;
}

Receiver::Connection::~Connection()
{
    if (socket >= 0) close(socket);
}

Receiver::Receiver(ReceiverOptions options, Machines machines, std::function<void(std::shared_ptr<const Finished>)> show,
                   std::function<void()> changed)
    : options_(std::move(options)), machines_(std::move(machines)), show_(std::move(show)), changed_(std::move(changed)),
      wake_(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)), received_(kReadAtOnce)
{
    if (wake_ < 0) throw std::system_error(errno, std::generic_category(), "eventfd");
    thread_ = std::thread([this] { Run(); });
}

Receiver::~Receiver()
{
    stop_ = true;
    WakeUp();
    thread_.join();
    lookup_ = {}; // These wait for their commands, which `stop_` ends, and then write to `wake_`.
    leftover_.clear();
    close(wake_);
}

ReceiverStatus Receiver::Status() const
{
    const std::lock_guard hold(lock_);
    return status_;
}

CameraUse Receiver::Camera() const
{
    const std::lock_guard hold(lock_);
    return camera_;
}

void Receiver::SetCamera(CameraUse camera)
{
    {
        const std::lock_guard hold(lock_);
        if (camera == camera_ || !IsFeedSize(camera.size)) return;
        camera_ = camera;
    }
    WakeUp();
}

void Receiver::WakeUp()
{
    const uint64_t one = 1;
    [[maybe_unused]] const auto written = write(wake_, &one, sizeof one); // Fails only when it is set already.
}

void Receiver::Do(std::function<void(Time)> work)
{
    {
        const std::lock_guard hold(lock_);
        todo_.push_back(std::move(work));
    }
    WakeUp();
}

void Receiver::Answer(uint64_t question, bool allow)
{
    Do([this, question, allow](Time now) {
        for (auto& c : connections_) {
            if (c.gone || c.stage != Stage::Asking || c.question != question) continue;
            if (!allow) {
                refused_.insert(c.who.who.id);
                Close(c, CloseReason::NotApproved, QStringLiteral("You refused ") + ShownName(c.who.who.name) + QLatin1Char('.'), now);
            } else {
                machines_.Add({ c.who.who.id, c.who.who.userId, c.who.who.name });
                Admit(c, now);
            }
        }
    });
}

void Receiver::Forget(const std::string& id)
{
    machines_.Remove(id);
    Do([this, id](Time now) {
        Connection* c = Current();
        if (c && c->stage == Stage::Live && c->who.who.id == id)
            Close(*c, CloseReason::NotApproved, QStringLiteral("You removed ") + ShownName(c->who.who.name) + QLatin1Char('.'), now);
    });
}

void Receiver::Sleep()
{
    const auto done = std::make_shared<std::promise<void>>();
    auto told = done->get_future();
    Do([this, done](Time now) {
        CloseAll(CloseReason::Sleep, QStringLiteral("This computer went to sleep."), now);
        done->set_value();
    });
    told.wait_for(std::chrono::milliseconds(500));
}

void Receiver::Wake()
{
    Do([this](Time now) {
        lookAt_ = now;
        for (auto& c : connections_) c.recheckAt = now;
    });
}

void Receiver::Run()
{
    while (!stop_) {
        Work(Now());
        Tell();
        Wait();
    }
    if (listener_ >= 0) close(listener_);
    listener_ = -1;
    CloseAll(CloseReason::SwitchedOff, {}, Now());
    while (!connections_.empty()) {
        for (auto& c : connections_) Step(c, Now());
        connections_.remove_if([](const Connection& c) { return c.gone; });
        if (!connections_.empty()) Wait();
    }
    show_(nullptr);
}

// Until something happens, or it is time to look at the clock.
void Receiver::Wait()
{
    std::vector<pollfd> all{ { wake_, POLLIN, 0 } };
    if (listener_ >= 0 && !acceptLater_) all.push_back({ listener_, POLLIN, 0 });
    acceptLater_ = false;
    for (const auto& c : connections_)
        if (c.stage != Stage::Checking) all.push_back({ c.socket, POLLIN, 0 }); // Not a byte is read before the check.
    poll(all.data(), all.size(), stop_ ? 20 : kTickMs);
    uint64_t ignored = 0;
    [[maybe_unused]] const auto taken = read(wake_, &ignored, sizeof ignored);
}

void Receiver::Work(Time now)
{
    std::vector<std::function<void(Time)>> todo;
    {
        const std::lock_guard hold(lock_);
        todo.swap(todo_);
    }
    for (const auto& work : todo) work(now);

    Listen(now);
    Accept(now);
    for (auto& c : connections_) {
        try {
            Step(c, now);
        } catch (const std::exception& e) { // Out of memory, or the like. One connection must not take the app with it.
            Drop(c, QStringLiteral("The connection failed: ") + QString::fromUtf8(e.what()));
        }
    }
    for (auto& c : connections_)
        if (c.gone && c.check.valid()) leftover_.push_back(std::move(c.check));
    connections_.remove_if([](const Connection& c) { return c.gone; });
    std::erase_if(leftover_, [](const auto& f) { return IsReady(f); });
}

// Listening

void Receiver::Listen(Time now)
{
    if (listener_ >= 0) {
        if (now < lookAt_) return;
        lookAt_ = now + kAddressEveryMs;
        if (!options_.hasAddress(ownAddress_)) StopListening(kNoTailscale);
        return;
    }
    if (!lookup_.valid()) {
        if (now < lookAt_) return;
        lookup_ = std::async(std::launch::async, [this] {
            std::string address;
            try {
                address = OwnAddress(AskTailscale(options_.tailscale, { QStringLiteral("status"), QStringLiteral("--json") }, stop_));
                if (options_.loopback && !address.empty()) address = "127.0.0.1";
            } catch (const std::exception&) {
                address.clear();
            }
            WakeUp();
            return address;
        });
    }
    if (!IsReady(lookup_)) return;
    ownAddress_ = lookup_.get();
    lookAt_ = now + kAddressEveryMs;
    if (ownAddress_.empty()) return StopListening(kNoTailscale);

    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(options_.port);
    // Without it, the port of a connection that was just closed could not be had again for a minute. Two programs can
    // still not listen on the same one.
    const int again = 1;
    listener_ = inet_pton(AF_INET, ownAddress_.c_str(), &at.sin_addr) == 1
        ? socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0) : -1;
    if (listener_ < 0 || setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &again, sizeof again)
        || bind(listener_, reinterpret_cast<const sockaddr*>(&at), sizeof at) || listen(listener_, 4)) {
        const int error = errno;
        return StopListening(error == EADDRINUSE ? QStringLiteral("Another program uses port %1.").arg(options_.port)
                                                 : QStringLiteral("DeskCam cannot listen (%1).").arg(QString::fromLocal8Bit(std::strerror(error))));
    }
    offReason_.clear();
}

void Receiver::StopListening(const QString& why)
{
    if (listener_ >= 0) close(listener_);
    listener_ = -1;
    offReason_ = why;
    for (auto& c : connections_) Drop(c, offReason_);
}

void Receiver::Accept(Time now)
{
    while (listener_ >= 0) {
        sockaddr_in from{};
        socklen_t size = sizeof from;
        const int s = accept4(listener_, reinterpret_cast<sockaddr*>(&from), &size, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (s < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            acceptLater_ = errno != EAGAIN;
            return;
        }
        if (connections_.size() >= kMaxConnections) {
            close(s);
            continue;
        }
        auto& c = connections_.emplace_back();
        c.socket = s;
        const int noDelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof noDelay);
        char text[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &from.sin_addr, text, sizeof text);
        c.address = text;
        c.port = ntohs(from.sin_port);
        c.connectedAt = now;
        c.check = StartCheck(c);
    }
}

// Who is it?

std::future<Checked> Receiver::StartCheck(const Connection& c)
{
    return std::async(std::launch::async, [this, address = c.address, port = c.port] {
        Checked checked = CheckOtherEnd(options_.tailscale, address, port, stop_);
        WakeUp();
        return checked;
    });
}

void Receiver::FinishCheck(Connection& c, Time now)
{
    Checked checked = c.check.get();
    if (c.stage == Stage::Closing) return;
    if (c.stage != Stage::Checking) {
        if (!checked.who || checked.who.id != c.who.who.id || checked.who.userId != c.who.who.userId)
            return Drop(c, QStringLiteral("Tailscale no longer says that ") + ShownName(c.who.who.name) + QStringLiteral(" is yours."));
        c.who.link = checked.link;
        c.recheckAt = now + options_.recheck;
        return;
    }
    if (!checked.who) return Drop(c, WhyRefused(checked.who.refusal));
    if (Connection* old = Current()) {
        if (old->who.who.id != checked.who.id) return Close(c, CloseReason::Busy, {}, now);
        // After a break in the network it is back before we noticed that the old connection is dead.
        Close(*old, CloseReason::Busy, ShownName(checked.who.name) + QStringLiteral(" connected again."), now);
    }
    c.who = std::move(checked);
    c.stage = Stage::Hello;
    c.recheckAt = now + options_.firstRecheck;
}

// The one that is let in, or about to be.
Receiver::Connection* Receiver::Current()
{
    for (auto& c : connections_)
        if (!c.gone && (c.stage == Stage::Hello || c.stage == Stage::Asking || c.stage == Stage::Live)) return &c;
    return nullptr;
}

// One connection

void Receiver::Step(Connection& c, Time now)
{
    if (c.gone) return;
    if (IsReady(c.check)) FinishCheck(c, now);
    if (c.gone || c.stage == Stage::Checking) return;
    Read(c, now);
    if (!c.gone) KeepTime(c, now);
}

void Receiver::Read(Connection& c, Time now)
{
    // There may be more after these; the others get their turn first.
    for (int i = 0; i < kReadsInARow && !c.gone; ++i) {
        const ssize_t got = recv(c.socket, received_.data(), received_.size(), 0);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0 && errno == EAGAIN) return;
        if (c.stage == Stage::Closing) { // Whatever still comes is thrown away.
            c.gone = got <= 0;
            continue;
        }
        if (got <= 0) return Drop(c, c.stage == Stage::Hello ? QString() : Lost(ShownName(c.who.who.name)));
        c.lastRead = now;
        try {
            c.reader.Append({ received_.data(), size_t(got) });
            while (c.stage != Stage::Closing && !c.gone) {
                const auto message = c.reader.Next();
                if (!message) break;
                Handle(c, *message, now);
            }
        } catch (const ProtocolError& e) {
            const std::string error = e.what();
            const QString name = ShownName(c.who.who.name);
            const QString why = error == "version" ? name + QStringLiteral(" has another version of DeskCam.")
                : name + QStringLiteral(" sent something that breaks the rules (%1).").arg(QString::fromStdString(error));
            if (error == "version") Close(c, CloseReason::OtherVersion, why, now);
            else if (c.stage == Stage::Hello) Drop(c, why);
            else Close(c, CloseReason::BadMessage, why, now);
        }
    }
}

void Receiver::Handle(Connection& c, const Message& m, Time now)
{
    switch (m.type) {
    case MessageType::Hello: {
        const Identity& who = c.who.who;
        if (refused_.contains(who.id))
            return Close(c, CloseReason::NotApproved, ShownName(who.name) + QStringLiteral(" asked again after you refused it."), now);
        if (machines_.Has(who.id, who.userId)) return Admit(c, now);
        c.stage = Stage::Asking;
        c.askedAt = now;
        c.question = ++questions_;
        return Send(c, WaitMessage(), now);
    }
    case MessageType::Frame:
        return Frame(c, m, now);
    case MessageType::Close:
        // It reads no more, so there is nobody to answer.
        return Drop(c, WhySenderClosed(m.reason, ShownName(c.who.who.name)));
    default:
        return;
    }
}

void Receiver::Admit(Connection& c, Time now)
{
    c.stage = Stage::Live;
    reason_.clear();
    Send(c, WelcomeMessage(), now);
    // CAMERA follows in KeepTime, as at every later change.
}

void Receiver::Frame(Connection& c, const Message& m, Time now)
{
    const CameraUse wanted = *c.sentCamera; // A frame is only allowed after it was sent.
    if (!wanted.inUse || !(m.size == wanted.size)) {
        c.waitForKey = true;
        return;
    }
    if (c.waitForKey && !m.flag) return;
    c.waitForKey = c.askForKey = false;
    try {
        if (!c.decoder) c.decoder = std::make_unique<H264Decoder>(wanted.size);
        auto picture = std::make_shared<Finished>();
        picture->size = wanted.size;
        if (c.decoder->Decode(m.data, picture->i420)) {
            c.failures = c.withoutPicture = 0;
            show_(std::move(picture));
            return;
        }
        if (++c.withoutPicture < kMaxWithoutPicture) return;
    } catch (const std::runtime_error&) {
    }
    ++c.failures;
    c.withoutPicture = 0;
    c.decoder = nullptr;
    c.waitForKey = c.askForKey = true;
    if (c.failures >= kMaxFailures)
        Close(c, CloseReason::Codec, QStringLiteral("The picture of ") + ShownName(c.who.who.name) + QStringLiteral(" could not be decoded."), now);
}

void Receiver::KeepTime(Connection& c, Time now)
{
    const QString name = ShownName(c.who.who.name);
    if (c.stage == Stage::Closing) {
        c.gone = now >= c.closingUntil;
        return;
    }
    if (c.stage == Stage::Hello) {
        if (now >= c.connectedAt + options_.hello) Drop(c, name + QStringLiteral(" connected but said nothing."));
        return;
    }
    if (now >= c.lastRead + options_.silence)
        return Close(c, CloseReason::Silent, name + QStringLiteral(" was silent for too long."), now);
    if (c.stage == Stage::Asking && now >= c.askedAt + options_.approval)
        return Close(c, CloseReason::NoAnswer, QStringLiteral("Nobody answered whether ") + name + QStringLiteral(" may send its picture."), now);

    if (c.stage == Stage::Live) {
        const CameraUse camera = Camera();
        if (c.sentCamera != camera) {
            c.sentCamera = camera;
            c.decoder = nullptr;
            c.withoutPicture = 0;
            c.waitForKey = true;
            c.askForKey = false;
            if (camera.inUse) c.reader.AllowFrames();
            show_(nullptr); // The next app must not see the picture of before.
            Send(c, CameraMessage(camera.size, camera.inUse), now);
        } else if (c.askForKey && now >= c.keyAskedAt + kKeyEveryMs) {
            c.askForKey = false;
            c.keyAskedAt = now;
            Send(c, KeyMessage(), now);
        }
    }
    if (!c.gone && now >= c.lastWrite + options_.ping) Send(c, PingMessage(), now);
    if (!c.gone && !c.check.valid() && now >= c.recheckAt) c.check = StartCheck(c);
}

void Receiver::Send(Connection& c, const Bytes& message, Time now)
{
    // These are a few bytes each. If they do not fit, the other side has read nothing for very long.
    if (send(c.socket, message.data(), message.size(), MSG_NOSIGNAL) != ssize_t(message.size()))
        return Drop(c, Lost(ShownName(c.who.who.name)));
    c.lastWrite = now;
}

void Receiver::Close(Connection& c, CloseReason reason, const QString& why, Time now)
{
    Send(c, CloseMessage(reason), now);
    if (!c.gone) shutdown(c.socket, SHUT_WR);
    Ended(c, why);
    c.stage = Stage::Closing;
    c.closingUntil = now + kDrainMs;
}

void Receiver::Drop(Connection& c, const QString& why)
{
    if (c.gone) return;
    c.gone = true;
    Ended(c, why);
}

// From here on this connection has no say.
void Receiver::Ended(Connection& c, const QString& why)
{
    if (c.stage == Stage::Closing) return;
    c.decoder = nullptr;
    if (c.stage == Stage::Live) show_(nullptr);
    // A stranger must not hide why the picture of a known machine ended.
    const bool stranger = c.stage == Stage::Checking;
    if (why.isEmpty() || (stranger && !reason_.isEmpty() && !reasonOfStranger_)) return;
    reason_ = why;
    reasonOfStranger_ = stranger;
}

void Receiver::CloseAll(CloseReason reason, const QString& why, Time now)
{
    for (auto& c : connections_) {
        if (c.gone) continue;
        if (c.stage == Stage::Asking || c.stage == Stage::Live) Close(c, reason, why, now);
        else if (c.stage != Stage::Closing) Drop(c, {});
    }
}

void Receiver::Tell()
{
    using enum ReceiverStatus::State;
    ReceiverStatus s;
    if (const Connection* c = Current(); c && c->stage != Stage::Hello) {
        s.state = c->stage == Stage::Live ? Connected : Asking;
        s.name = ShownName(c->who.who.name);
        s.question = c->stage == Stage::Asking ? c->question : 0;
        s.link = c->who.link;
        s.inUse = Camera().inUse;
    } else if (listener_ >= 0) {
        s.state = Waiting;
    } else if (!offReason_.isEmpty()) {
        s.state = Off;
    }
    s.reason = s.state == Off ? offReason_ : reason_;
    {
        const std::lock_guard hold(lock_);
        if (s == status_) return;
        status_ = std::move(s);
    }
    changed_();
}

}
