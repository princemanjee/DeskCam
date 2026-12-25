#include "sender.h"

#include "composer.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <linux/sockios.h>
#include <linux/tcp.h> // Not netinet/tcp.h: its tcp_info ends before the shortest round trip.
#include <netinet/in.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <system_error>
#include <unistd.h>

namespace deskcam {

namespace {
constexpr int64_t kTickMs = 250; // How often to look at the clock when nothing happens.
constexpr int kPicturesPerSecond = 30;
constexpr int64_t kFrameUs = 1'000'000 / kPicturesPerSecond;
constexpr int kSendBuffer = 256 * 1024; // Small, or frames that wait in it are a delay nobody sees.
constexpr size_t kReadAtOnce = 16 * 1024;
constexpr size_t kFrameHead = 16;
constexpr int kMaxEncoderFailures = 3;

int64_t Microseconds()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
int64_t Now() { return Microseconds() / 1000; }

template <class T> bool IsReady(const std::future<T>& f)
{
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

uint32_t MostBits(Size size) { return size.height == 1080 ? 10'000'000 : 6'000'000; }
}

QString StatusLine(const SenderStatus& s)
{
    using enum SenderStatus::State;
    const QString link = s.link == Link::Direct ? QStringLiteral(" (direct)")
        : s.link == Link::Relayed               ? QStringLiteral(" (relayed, slower)")
                                                : QString();
    switch (s.state) {
    case Connecting: return QStringLiteral("Connecting to ") + s.name + QStringLiteral("...");
    case Asking: return QStringLiteral("Waiting until ") + s.name + QStringLiteral(" allows this computer");
    case Connected:
        return s.wanted ? QStringLiteral("Sending to ") + s.name + link
                        : QStringLiteral("Connected to ") + s.name + link + QStringLiteral(", its camera is not in use");
    case Retrying: return QStringLiteral("Sending to ") + s.name + QStringLiteral(": ") + s.reason + QStringLiteral(" Trying again...");
    default: return QStringLiteral("Not sending: ") + s.reason;
    }
}

FeedSender::Connection::~Connection()
{
    if (socket >= 0) close(socket);
}

FeedSender::FeedSender(SenderOptions options, Peer to, std::unique_ptr<Pictures> pictures, std::function<void()> changed)
    : options_(std::move(options)), to_(std::move(to)), name_(ShownName(to_.name)), pictures_(std::move(pictures)),
      changed_(std::move(changed)), wake_(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)), received_(kReadAtOnce)
{
    if (wake_ < 0) throw std::system_error(errno, std::generic_category(), "eventfd");
    now_.name = name_;
    status_ = now_;
    thread_ = std::thread([this] { Run(); });
}

FeedSender::~FeedSender()
{
    stop_ = true;
    WakeUp();
    thread_.join();
    leftover_.clear(); // These wait for their commands, which `stop_` ends, and then write to `wake_`.
    close(wake_);
}

SenderStatus FeedSender::Status() const
{
    const std::lock_guard hold(lock_);
    return status_;
}

void FeedSender::WakeUp()
{
    const uint64_t one = 1;
    [[maybe_unused]] const auto written = write(wake_, &one, sizeof one); // Fails only when it is set already.
}

void FeedSender::Do(std::function<void()> work)
{
    {
        const std::lock_guard hold(lock_);
        todo_.push_back(std::move(work));
    }
    WakeUp();
}

void FeedSender::Sleep()
{
    const auto done = std::make_shared<std::promise<void>>();
    auto told = done->get_future();
    Do([this, done] {
        if (now_.state != SenderStatus::State::Off && !asleep_) {
            asleep_ = true;
            Goodbye(CloseReason::Sleep);
            Retry(QStringLiteral("This computer was asleep."));
        }
        done->set_value();
    });
    told.wait_for(std::chrono::milliseconds(options_.goodbye + 500));
}

void FeedSender::Wake()
{
    Do([this] {
        if (!asleep_) return;
        asleep_ = false;
        failures_ = 0;
        // From here it was the sleep that ended it, so an answer that takes a while is no reason to stop.
        wasWelcome_ = true;
        Retry(QStringLiteral("This computer was asleep."));
    });
}

void FeedSender::Run()
{
    while (!stop_) {
        try {
            Work(Now());
        } catch (const std::exception& e) { // Out of memory, or the like. It must not take the app with it.
            SwitchOff(QStringLiteral("Sending failed: ") + QString::fromUtf8(e.what()));
        }
        Tell();
        Wait();
    }
    Goodbye(CloseReason::SwitchedOff);
}

void FeedSender::Work(Time now)
{
    std::vector<std::function<void()>> todo;
    {
        const std::lock_guard hold(lock_);
        todo.swap(todo_);
    }
    for (const auto& work : todo) work();
    std::erase_if(leftover_, [](const auto& f) { return IsReady(f); });
    if (now_.state == SenderStatus::State::Off || asleep_) return;
    if (link_) Step(now);
    else if (now >= connectAt_) Connect(now);
}

// Until something happens, the next picture is due, or it is time to look at the clock.
void FeedSender::Wait()
{
    pollfd all[2]{ { wake_, POLLIN, 0 }, { -1, 0, 0 } };
    if (link_ && !link_->connected) all[1] = { link_->socket, POLLOUT, 0 };
    // Not while the identity is checked: not a byte is read before that.
    else if (link_ && link_->greeted) all[1] = { link_->socket, short(link_->out.empty() ? POLLIN : POLLIN | POLLOUT), 0 };
    int64_t wait = std::min(kTickMs, options_.ping / 4) * 1000;
    if (link_ && link_->wanted) wait = std::clamp<int64_t>(dueAt_ - Microseconds(), 0, wait);
    const timespec time{ time_t(wait / 1'000'000), long(wait % 1'000'000 * 1000) };
    ppoll(all, 2, &time, nullptr);
    uint64_t ignored = 0;
    [[maybe_unused]] const auto taken = read(wake_, &ignored, sizeof ignored);
}

// The connection

void FeedSender::Connect(Time now)
{
    link_ = std::make_unique<Connection>();
    auto& c = *link_;
    c.startedAt = now;
    rate_.ConnectAgain();

    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(options_.port);
    const std::string& address = options_.address.empty() ? to_.address : options_.address;
    c.socket = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (c.socket < 0 || inet_pton(AF_INET, address.c_str(), &at.sin_addr) != 1) return Lost();
    const int noDelay = 1;
    setsockopt(c.socket, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof noDelay);
    setsockopt(c.socket, SOL_SOCKET, SO_SNDBUF, &kSendBuffer, sizeof kSendBuffer);
    if (connect(c.socket, reinterpret_cast<const sockaddr*>(&at), sizeof at) && errno != EINPROGRESS) return Lost();
    Prepare(lastSize_); // Before the first picture is wanted.
}

void FeedSender::Step(Time now)
{
    if (!link_->connected) FinishConnect(now);
    if (link_ && IsReady(link_->check)) FinishCheck(now);
    if (!link_ || !link_->greeted) return;
    Read(now); // First: why the other side closed may be in there.
    if (link_) Flush();
    if (link_) KeepTime(now);
    if (link_ && link_->wanted) Picture();
}

void FeedSender::FinishConnect(Time now)
{
    auto& c = *link_;
    pollfd p{ c.socket, POLLOUT, 0 };
    if (poll(&p, 1, 0) <= 0) {
        if (now >= c.startedAt + options_.connect) Lost();
        return;
    }
    int error = 0;
    socklen_t length = sizeof error;
    if (getsockopt(c.socket, SOL_SOCKET, SO_ERROR, &error, &length) || error) return Lost();

    sockaddr_in there{};
    socklen_t size = sizeof there;
    char text[INET_ADDRSTRLEN]{};
    if (getpeername(c.socket, reinterpret_cast<sockaddr*>(&there), &size) || !inet_ntop(AF_INET, &there.sin_addr, text, sizeof text))
        return Lost();
    c.address = text;
    c.port = ntohs(there.sin_port);
    c.connected = true;
    StartCheck();
}

void FeedSender::StartCheck()
{
    link_->check = std::async(std::launch::async, [this, address = link_->address, port = link_->port] {
        Checked checked = CheckOtherEnd(options_.tailscale, address, port, stop_);
        WakeUp();
        return checked;
    });
}

// Goes on only if the machine that the owner chose is at the other end.
void FeedSender::FinishCheck(Time now)
{
    Checked checked = link_->check.get();
    if (checked.who && checked.who.id != to_.id) checked.who.refusal = "unknown";
    if (!checked.who) {
        Leave(); // Not a word to a stranger.
        const std::string& why = checked.who.refusal;
        const QString text = why == "tailscale-off" ? QStringLiteral("Tailscale is not running.")
            : why == "self-tagged" ? QStringLiteral("This computer has a Tailscale tag, so it belongs to no user.")
            : why == "unknown" ? QStringLiteral("Tailscale does not know who answered as ") + name_ + QLatin1Char('.')
            : why == "this-machine" ? QStringLiteral("That is this computer itself.")
            : name_ + QStringLiteral(" is not one of your own machines.");
        if (wasWelcome_ && (why == "tailscale-off" || why == "unknown")) Retry(text);
        else SwitchOff(text);
        return;
    }
    auto& c = *link_;
    c.link = checked.link;
    c.recheckAt = now + (c.greeted ? options_.recheck : options_.firstRecheck);
    if (c.greeted) return;
    c.greeted = true;
    c.lastRead = now;
    Write(HelloMessage());
}

void FeedSender::Read(Time now)
{
    while (link_) {
        const ssize_t got = recv(link_->socket, received_.data(), received_.size(), 0);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0 && errno == EAGAIN) return;
        if (got <= 0) return Lost();
        link_->lastRead = now;
        try {
            link_->reader.Append({ received_.data(), size_t(got) });
            while (link_) {
                const auto message = link_->reader.Next();
                if (!message) break;
                link_->answered = true;
                Handle(*message);
            }
        } catch (const ProtocolError& e) {
            const std::string error = e.what();
            const bool version = error == "version";
            Goodbye(version ? CloseReason::OtherVersion : CloseReason::BadMessage);
            SwitchOff(version ? name_ + QStringLiteral(" has another version of DeskCam.")
                              : name_ + QStringLiteral(" sent something that breaks the rules (%1).").arg(QString::fromStdString(error)));
        }
    }
}

void FeedSender::Handle(const Message& m)
{
    auto& c = *link_;
    switch (m.type) {
    case MessageType::Wait:
        now_.state = SenderStatus::State::Asking;
        break;
    case MessageType::Welcome:
        wasWelcome_ = true;
        failures_ = 0;
        now_.state = SenderStatus::State::Connected;
        now_.reason.clear();
        break;
    case MessageType::Camera:
        lastSize_ = m.size;
        c.needsKey = true;
        repeats_ = 0;
        if (!m.flag) {
            c.wanted.reset();
            pictures_->Rest();
        } else {
            // Black until there is a new picture, never the one of before the pause.
            i420_ = BlackI420(m.size);
            c.wanted = m.size;
            dueAt_ = Microseconds();
        }
        break;
    case MessageType::Key:
        c.needsKey = true;
        break;
    case MessageType::Close:
        Closed(m.reason);
        break;
    default:
        break;
    }
}

void FeedSender::Closed(uint16_t reason)
{
    Leave(); // It reads no more, so there is nobody to answer.
    switch (CloseReason(reason)) {
    case CloseReason::SwitchedOff: return SwitchOff(name_ + QStringLiteral(" switched Receive off."));
    case CloseReason::OtherVersion: return SwitchOff(name_ + QStringLiteral(" has another version of DeskCam."));
    case CloseReason::NotApproved: return SwitchOff(name_ + QStringLiteral(" does not allow this computer to send."));
    case CloseReason::NoAnswer: return SwitchOff(QStringLiteral("Nobody answered the question on ") + name_ + QLatin1Char('.'));
    case CloseReason::Busy: return SwitchOff(name_ + QStringLiteral(" already gets a picture from another machine."));
    case CloseReason::BadMessage: return SwitchOff(name_ + QStringLiteral(" did not understand this computer."));
    case CloseReason::Silent: return Retry(QStringLiteral("The connection to ") + name_ + QStringLiteral(" was lost."));
    case CloseReason::Codec: return SwitchOff(name_ + QStringLiteral(" could not show the picture."));
    case CloseReason::Sleep: return Retry(name_ + QStringLiteral(" went to sleep."));
    default: return SwitchOff(name_ + QStringLiteral(" closed the connection (reason %1).").arg(reason));
    }
}

// The other side is gone without a word, or was never there.
void FeedSender::Lost()
{
    Leave();
    if (wasWelcome_) Retry(QStringLiteral("The connection to ") + name_ + QStringLiteral(" was lost."));
    else SwitchOff(name_ + QStringLiteral(" refused, is off or does not have Receive on."));
}

void FeedSender::KeepTime(Time now)
{
    auto& c = *link_;
    if (now >= c.lastRead + (c.answered ? options_.silence : options_.answer)) {
        Goodbye(CloseReason::Silent);
        return Lost();
    }
    // A frame that is still on its way says that we are here.
    if (c.out.empty() && now >= c.lastWrite + options_.ping) Write(PingMessage());
    if (link_ && !link_->check.valid() && now >= link_->recheckAt) StartCheck();
}

void FeedSender::Write(Bytes message)
{
    link_->out.push_back(std::move(message));
    Flush();
}

// As much as the socket takes; poll() wakes the thread for the rest.
void FeedSender::Flush()
{
    auto& c = *link_;
    while (!c.out.empty()) {
        const Bytes& first = c.out.front();
        const ssize_t sent = send(c.socket, first.data() + c.written, first.size() - c.written, MSG_NOSIGNAL);
        if (sent < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN) return;
            return Lost();
        }
        c.lastWrite = Now();
        c.written += size_t(sent);
        c.handedOver += uint64_t(sent);
        if (c.written < first.size()) continue;
        c.out.pop_front();
        c.written = 0;
    }
}

FeedSender::Load FeedSender::LoadOf() const
{
    const auto& c = *link_;
    Load load;
    int inSocket = 0; // Not sent yet, or on the wire.
    if (ioctl(c.socket, SIOCOUTQ, &inSocket)) inSocket = 0;
    load.waiting = uint64_t(std::max(inSocket, 0));
    load.delivered = c.handedOver - std::min(c.handedOver, load.waiting);
    for (const auto& message : c.out) load.waiting += message.size();
    load.waiting -= c.written;
    tcp_info info{};
    socklen_t size = sizeof info;
    if (!getsockopt(c.socket, IPPROTO_TCP, TCP_INFO, &info, &size) && info.tcpi_min_rtt < 10'000'000)
        load.roundTrip = info.tcpi_min_rtt / 1e6;
    return load;
}

// The picture

void FeedSender::Prepare(Size size)
{
    const uint32_t bits = rate_.Bits(MostBits(size));
    if (encoder_ && encoder_->PictureSize() == size) return encoder_->SetBitRate(bits);
    encoder_ = nullptr;
    try {
        encoder_ = std::make_unique<H264Encoder>(size, bits);
    } catch (const std::runtime_error&) {
        // Picture() finds out.
    }
}

// Sends the newest picture when it is time, unless too much is still on its way: then it is skipped, and never
// encoded. A frame that was encoded must be sent, because the next one builds on it.
void FeedSender::Picture()
{
    auto& c = *link_;
    const int64_t now = Microseconds();
    if (now < dueAt_) return;
    dueAt_ = std::max(dueAt_ + kFrameUs, now - kFrameUs); // Late ones are not made up for.

    const Load load = LoadOf();
    const bool behind = load.waiting >= rate_.MayWait(load.roundTrip);
    rate_.Look(double(now) / 1e6, load.delivered, behind, load.waiting >= rate_.MuchWaits(load.roundTrip));
    if (behind) return;

    const Size size = *c.wanted;
    if (pictures_->Next(size, i420_)) repeats_ = 0;
    // Again for a second, because the first one after a change is coarse, and for two more on a link so slow that it
    // is not fine by then. After that a still picture costs nothing.
    else if (!c.needsKey && ++repeats_ > kPicturesPerSecond && (repeats_ > 3 * kPicturesPerSecond || !encoder_ || encoder_->IsAsFineAsItGets())) return;

    Prepare(size);
    if (!encoder_) return EncoderFailed();
    lastTime_ = std::max(lastTime_ + 1, now);
    bool key = c.needsKey;
    Bytes data;
    try {
        data = encoder_->Encode(i420_, uint64_t(lastTime_), key, rate_.LargestFrame());
    } catch (const std::runtime_error&) {
        return EncoderFailed();
    }
    encoderFailures_ = 0;
    if (data.size() > kMaxFrameBody - kFrameHead) {
        rate_.HalveFrom(encoder_->BitRate());
        encoder_ = nullptr;
        c.needsKey = true;
        return;
    }
    c.needsKey = false;
    Write(FrameMessage(uint64_t(lastTime_), size, key, data));
}

void FeedSender::EncoderFailed()
{
    encoder_ = nullptr;
    link_->needsKey = true;
    if (++encoderFailures_ < kMaxEncoderFailures) return;
    Goodbye(CloseReason::Codec);
    SwitchOff(QStringLiteral("This computer could not encode the picture."));
}

// The end

// Tells the other side why, and closes. Takes up to `goodbye`.
void FeedSender::Goodbye(CloseReason reason)
{
    if (link_ && link_->greeted) {
        auto& c = *link_;
        // A message that is partly gone must be whole, or CLOSE would be read as a part of it.
        Bytes rest;
        if (c.written) rest.assign(c.out.front().begin() + ptrdiff_t(c.written), c.out.front().end());
        const Bytes close = CloseMessage(reason);
        rest.insert(rest.end(), close.begin(), close.end());

        const Time end = Now() + options_.goodbye;
        const auto wait = [&](short what) {
            pollfd p{ c.socket, what, 0 };
            poll(&p, 1, 20);
        };
        const auto again = [] { return errno == EAGAIN || errno == EINTR; };
        size_t at = 0;
        bool broken = false;
        while (at < rest.size() && !broken && Now() < end) {
            const ssize_t sent = send(c.socket, rest.data() + at, rest.size() - at, MSG_NOSIGNAL);
            if (sent >= 0) at += size_t(sent);
            else if (again()) wait(POLLOUT);
            else broken = true;
        }
        // Not closed yet: with unread data TCP would reset the connection, and CLOSE could be lost.
        if (!broken) shutdown(c.socket, SHUT_WR);
        while (!broken && Now() < end) {
            const ssize_t got = recv(c.socket, received_.data(), received_.size(), 0);
            if (got < 0 && again()) wait(POLLIN);
            else broken = got <= 0;
        }
    }
    Leave();
}

// Ends the connection without a word.
void FeedSender::Leave()
{
    if (link_ && link_->check.valid()) leftover_.push_back(std::move(link_->check));
    link_ = nullptr;
    encoder_ = nullptr;
    repeats_ = 0;
    pictures_->Rest();
}

void FeedSender::Retry(const QString& why)
{
    now_.state = SenderStatus::State::Retrying;
    now_.reason = why;
    connectAt_ = Now() + options_.retry[std::min(failures_, options_.retry.size() - 1)];
    ++failures_;
}

void FeedSender::SwitchOff(const QString& why)
{
    Leave();
    now_.state = SenderStatus::State::Off;
    now_.reason = why;
}

void FeedSender::Tell()
{
    const bool on = link_ && now_.state == SenderStatus::State::Connected;
    now_.link = on ? link_->link : Link::Unknown;
    now_.wanted = on ? link_->wanted : std::nullopt;
    {
        const std::lock_guard hold(lock_);
        if (now_ == status_) return;
        status_ = now_;
    }
    changed_();
}

}
