#include "app/feed_sender.h"

#include "app/feed.h"
#include "core/camera_ids.h"

#include <ws2tcpip.h>
#include <mstcpip.h>

#include <algorithm>
#include <chrono>

namespace deskcam {

namespace {
constexpr DWORD kTickMs = 250; // How often to look at the clock when nothing happens.
constexpr uint64_t kFrameUs = 1'000'000 / kFramesPerSecond;
constexpr int kSendBuffer = 256 * 1024; // Small, or frames that wait in it are a delay nobody sees.
constexpr size_t kReadAtOnce = 16 * 1024;
constexpr size_t kFrameHead = 16;
constexpr int kMaxEncoderFailures = 3;

template <class T>
bool IsReady(const std::future<T>& f)
{
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

winrt::handle NewEvent(bool staysSet)
{
    return winrt::handle{ winrt::check_pointer(CreateEventW(nullptr, staysSet, FALSE, nullptr)) };
}

uint64_t Microseconds()
{
    static const int64_t unit = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return uint64_t(t.QuadPart / unit * 1'000'000 + t.QuadPart % unit * 1'000'000 / unit);
}

uint32_t MostBits(Size size) { return size.height == 1080 ? 10'000'000 : 6'000'000; }
}

std::wstring StatusLine(const SenderStatus& s)
{
    using enum SenderStatus::State;
    const std::wstring link = s.link == Link::Direct ? L" (direct)" : s.link == Link::Relayed ? L" (relayed, slower)" : L"";
    switch (s.state) {
    case Connecting: return L"Connecting to " + s.name + L"...";
    case Asking: return L"Waiting until " + s.name + L" allows this PC";
    case Connected: return s.inUse ? L"Sending to " + s.name + link : L"Connected to " + s.name + link + L", its camera is not in use";
    case Retrying: return L"Sending to " + s.name + L": " + s.reason + L" Trying again...";
    default: return L"Not sending: " + s.reason;
    }
}

FeedSender::FeedSender(SenderOptions options, Peer to, std::unique_ptr<Pictures> pictures, std::function<void()> changed)
    : options_(std::move(options)), to_(std::move(to)), name_(ShownName(to_.name)), pictures_(std::move(pictures)), changed_(std::move(changed)),
      wake_(NewEvent(false)), cancel_(NewEvent(true)),
      timer_(winrt::check_pointer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS))),
      received_(kReadAtOnce)
{
    WSADATA data;
    winrt::check_win32(WSAStartup(MAKEWORD(2, 2), &data));
    now_.name = name_;
    status_ = now_;
    thread_ = std::jthread([this](std::stop_token stop) { Run(stop); });
}

FeedSender::~FeedSender()
{
    thread_.request_stop();
    SetEvent(cancel_.get());
    SetEvent(wake_.get());
    thread_.join();
    leftover_.clear(); // Waits for them.
    WSACleanup();
}

SenderStatus FeedSender::Status() const
{
    std::lock_guard hold(lock_);
    return status_;
}

void FeedSender::Do(std::function<void()> work)
{
    {
        std::lock_guard hold(lock_);
        todo_.push_back(std::move(work));
    }
    SetEvent(wake_.get());
}

void FeedSender::Sleep()
{
    const auto done = std::make_shared<winrt::handle>(NewEvent(true));
    Do([this, done] {
        if (now_.state != SenderStatus::State::Off && !asleep_) {
            asleep_ = true;
            Goodbye(CloseReason::Sleep);
            Retry(L"This PC was asleep.");
        }
        SetEvent(done->get());
    });
    WaitForSingleObject(done->get(), options_.goodbye + 500);
}

void FeedSender::Wake()
{
    Do([this] {
        if (!asleep_) return;
        asleep_ = false;
        failures_ = 0;
        // From here it was the sleep that ended it, so an answer that takes a while is no reason to stop.
        wasWelcome_ = true;
        Retry(L"This PC was asleep.");
    });
}

void FeedSender::Run(std::stop_token stop)
{
    winrt::init_apartment();
    while (!stop.stop_requested()) {
        try {
            Work(GetTickCount64());
        } catch (...) { // Out of memory, or the like. It must not take the app with it.
            SwitchOff(L"Sending failed: " + std::wstring(winrt::to_message()));
        }
        Tell();
        Wait();
    }
    Goodbye(CloseReason::SwitchedOff);
    encoder_ = nullptr;
    winrt::uninit_apartment();
}

void FeedSender::Work(uint64_t now)
{
    std::vector<std::function<void()>> todo;
    {
        std::lock_guard hold(lock_);
        todo.swap(todo_);
    }
    for (const auto& work : todo) work();
    std::erase_if(leftover_, [](const auto& f) { return IsReady(f); });
    if (now_.state == SenderStatus::State::Off || asleep_) return;
    if (link_) Step(now);
    else if (now >= connectAt_) Connect(now);
}

void FeedSender::Wait()
{
    const HANDLE events[] = { wake_.get(), timer_.get() };
    const bool sending = link_ && link_->wanted;
    if (sending) {
        const uint64_t now = Microseconds();
        LARGE_INTEGER due;
        due.QuadPart = -int64_t(dueAt_ > now ? (dueAt_ - now) * 10 : 1);
        SetWaitableTimer(timer_.get(), &due, 0, nullptr, nullptr, FALSE);
    }
    WaitForMultipleObjects(sending ? 2 : 1, events, FALSE, std::min<DWORD>(kTickMs, options_.ping / 4));
}

// The connection

void FeedSender::Connect(uint64_t now)
{
    link_ = std::make_unique<Connection>();
    auto& c = *link_;
    c.startedAt = now;
    rate_.ConnectAgain();

    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(options_.port);
    const std::string& address = options_.address.empty() ? to_.address : options_.address;
    c.socket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    if (c.socket == INVALID_SOCKET || inet_pton(AF_INET, address.c_str(), &at.sin_addr) != 1) return Lost();
    const BOOL noDelay = TRUE;
    setsockopt(c.socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
    setsockopt(c.socket, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&kSendBuffer), sizeof(kSendBuffer));
    if (WSAEventSelect(c.socket, wake_.get(), FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE)
        || (connect(c.socket, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) && WSAGetLastError() != WSAEWOULDBLOCK))
        return Lost();
    // The first encoder of a program takes a fifth of a second. That is over when the first picture is wanted.
    Prepare(lastSize_);
}

void FeedSender::Step(uint64_t now)
{
    if (!link_->connected) FinishConnect(now);
    if (link_ && IsReady(link_->check)) FinishCheck(now);
    if (!link_ || !link_->greeted) return;
    Read(now); // First: why the other side closed may be in there.
    if (link_) Flush();
    if (link_) KeepTime(now);
    if (link_ && link_->wanted) Picture();
}

void FeedSender::FinishConnect(uint64_t now)
{
    auto& c = *link_;
    fd_set done, failed;
    FD_ZERO(&done);
    FD_ZERO(&failed);
    FD_SET(c.socket, &done);
    FD_SET(c.socket, &failed);
    const timeval none{};
    const int ready = select(0, nullptr, &done, &failed, &none);
    if (ready < 0 || FD_ISSET(c.socket, &failed) || (!ready && now >= c.startedAt + options_.connect)) return Lost();
    if (!ready) return;

    sockaddr_in there{};
    int size = sizeof(there);
    char text[INET_ADDRSTRLEN]{};
    if (getpeername(c.socket, reinterpret_cast<sockaddr*>(&there), &size) || !inet_ntop(AF_INET, &there.sin_addr, text, sizeof(text))) return Lost();
    c.address = text;
    c.port = ntohs(there.sin_port);
    c.connected = true;
    StartCheck();
}

void FeedSender::StartCheck()
{
    link_->check = std::async(std::launch::async, [this, address = link_->address, port = link_->port] {
        Checked checked = CheckOtherEnd(options_.tailscale, address, port, cancel_.get());
        SetEvent(wake_.get());
        return checked;
    });
}

// Goes on only if the machine that the owner chose is at the other end.
void FeedSender::FinishCheck(uint64_t now)
{
    Checked checked = link_->check.get();
    if (checked.who && checked.who.id != to_.id) checked.who.refusal = "unknown";
    if (!checked.who) {
        Leave(); // Not a word to a stranger.
        const std::string& why = checked.who.refusal;
        const std::wstring text = why == "tailscale-off" ? L"Tailscale is not running."
            : why == "self-tagged" ? L"This PC has a Tailscale tag, so it belongs to no user."
            : why == "unknown" ? L"Tailscale does not know who answered as " + name_ + L"."
            : why == "this-machine" ? L"That is this PC itself."
            : name_ + L" is not one of your own machines.";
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

void FeedSender::Read(uint64_t now)
{
    while (link_) {
        const int got = recv(link_->socket, reinterpret_cast<char*>(received_.data()), int(received_.size()), 0);
        if (got < 0 && WSAGetLastError() == WSAEWOULDBLOCK) return;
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
            SwitchOff(version ? name_ + L" has another version of DeskCam."
                : name_ + L" sent something that breaks the rules (" + std::wstring(error.begin(), error.end()) + L").");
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
            nv12_ = BlackNv12(m.size);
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
    case CloseReason::SwitchedOff: return SwitchOff(name_ + L" switched Receive off.");
    case CloseReason::OtherVersion: return SwitchOff(name_ + L" has another version of DeskCam.");
    case CloseReason::NotApproved: return SwitchOff(name_ + L" does not allow this PC to send.");
    case CloseReason::NoAnswer: return SwitchOff(L"Nobody answered the question on " + name_ + L".");
    case CloseReason::Busy: return SwitchOff(name_ + L" already gets a picture from another machine.");
    case CloseReason::BadMessage: return SwitchOff(name_ + L" did not understand this PC.");
    case CloseReason::Silent: return Retry(L"The connection to " + name_ + L" was lost.");
    case CloseReason::Codec: return SwitchOff(name_ + L" could not show the picture.");
    case CloseReason::Sleep: return Retry(name_ + L" went to sleep.");
    default: return SwitchOff(name_ + L" closed the connection (reason " + std::to_wstring(reason) + L").");
    }
}

// The other side is gone without a word, or was never there.
void FeedSender::Lost()
{
    Leave();
    if (wasWelcome_) Retry(L"The connection to " + name_ + L" was lost.");
    else SwitchOff(name_ + L" refused, is off or does not have Receive on.");
}

void FeedSender::KeepTime(uint64_t now)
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

// As much as the socket takes; FD_WRITE wakes the thread for the rest.
void FeedSender::Flush()
{
    auto& c = *link_;
    while (!c.out.empty()) {
        const Bytes& first = c.out.front();
        const int sent = send(c.socket, reinterpret_cast<const char*>(first.data()) + c.written, int(first.size() - c.written), 0);
        if (sent < 0) {
            if (WSAGetLastError() == WSAEWOULDBLOCK) return;
            return Lost();
        }
        c.lastWrite = GetTickCount64();
        c.written += size_t(sent);
        c.handedOver += uint64_t(sent);
        if (c.written < first.size()) continue;
        c.out.pop_front();
        c.written = 0;
    }
}

FeedSender::Load FeedSender::LoadOf()
{
    auto& c = *link_;
    Load load;
    load.delivered = c.handedOver;
    DWORD version = 0, bytes = 0;
    TCP_INFO_v0 info{};
    if (!WSAIoctl(c.socket, SIO_TCP_INFO, &version, sizeof(version), &info, sizeof(info), &bytes, nullptr, nullptr)) {
        // Whether BytesOut counts what was sent twice is not documented. If it is ever more than there was, it does.
        if (info.BytesOut > c.handedOver) c.countsTwice = true;
        const uint64_t notYet = uint64_t(info.BytesInFlight) + (c.countsTwice ? info.BytesRetrans : 0);
        // BytesOut also runs ahead with nothing sent again. In the tests, against a receiver on this PC that takes
        // 16 KB at a time, it counted 324 bytes or a multiple of that more with most frames, and was 100 KB ahead of
        // what the sender had given it after 15 seconds. From then on nothing ever seemed to wait, and no picture was
        // skipped. It cannot have delivered more than it was given, so by as much as it ever said so, it is ahead.
        // That is all of it only at a moment when nothing waits: while something does, it may be further ahead than
        // is known, and then less seems to wait than does.
        const uint64_t said = info.BytesOut > notYet ? info.BytesOut - notYet : 0;
        if (said > c.handedOver + c.ahead) c.ahead = said - c.handedOver;
        load.delivered = said > c.ahead ? said - c.ahead : 0;
        if (info.MinRttUs < 10'000'000) load.roundTrip = info.MinRttUs / 1e6;
    }
    load.waiting = c.handedOver - load.delivered;
    for (const auto& message : c.out) load.waiting += message.size();
    load.waiting -= c.written;
    return load;
}

// The picture

void FeedSender::Prepare(Size size)
{
    const uint32_t bits = rate_.Bits(MostBits(size));
    if (encoder_ && encoder_->PictureSize() == size) return encoder_->SetBitRate(bits);
    encoder_ = nullptr; // First: a GPU has only so many.
    try {
        encoder_ = std::make_unique<H264Encoder>(size, bits, kind_);
    } catch (const winrt::hresult_error&) {
        return; // Picture() finds out.
    }
    // An encoder that keeps to the bit rate by itself makes frames of any size, and with those the rules of before
    // do better: with the new ones the picture was a second old on a slow link.
    if (encoder_->SaysHowCoarse() || rulesOfBefore_) return;
    rulesOfBefore_ = true;
    rate_ = BitRate(BitRate::Rules::AsBefore);
    encoder_->SetBitRate(rate_.Bits(MostBits(size)));
}

// Sends the newest picture when it is time, unless too much is still on its way: then it is skipped, and never
// encoded. A frame that was encoded must be sent, because the next one builds on it.
void FeedSender::Picture()
{
    auto& c = *link_;
    const uint64_t now = Microseconds();
    if (now < dueAt_) return;
    dueAt_ = std::max(dueAt_ + kFrameUs, now - kFrameUs); // Late ones are not made up for.

    const Load load = LoadOf();
    // With an encoder that does not find again what moved while pictures were skipped, the frame after them is as
    // large as a whole new picture, and that one makes pictures wait again: with the encoder of Windows and text that
    // scrolls, 4 pictures a second came on a slow link, each a whole one. With such an encoder the picture is not
    // skipped but made as coarse as it gets: its frame is small then, because the picture before it is still near.
    // Not on a link that stands still: there every frame only waits. And when two large frames wait beside what may
    // wait anyway, it did not help, and pictures are skipped.
    const uint64_t mayWait = rate_.MayWait(load.roundTrip);
    const bool behind = load.waiting >= mayWait;
    rate_.Look(now / 1e6, load.delivered, behind, load.waiting >= rate_.MuchWaits(load.roundTrip));
    const bool moves = load.delivered > c.delivered;
    c.delivered = load.delivered;
    const bool coarsest = behind && moves && encoder_ && encoder_->SkippingGainsNothing() && load.waiting < mayWait + 2 * rate_.LargestFrame();
    if (behind && !coarsest) return;

    const Size size = *c.wanted;
    if (pictures_->Next(size, nv12_)) repeats_ = 0;
    // Again for a second, because the first one after a change is coarse, and after that until it is as fine as it
    // gets on this link, however long that takes. Then a still picture costs nothing.
    else if (!c.needsKey && ++repeats_ > int(kFramesPerSecond) && (!encoder_ || encoder_->IsAsFineAsItGets())) return;

    Prepare(size);
    if (!encoder_) return EncoderFailed();
    lastTime_ = std::max(lastTime_ + 1, now);
    bool key = c.needsKey;
    Bytes data;
    try {
        // No frame is larger than the link carries in a fifth of a second: a larger one makes the picture late by
        // itself, however empty the link is.
        data = encoder_->Encode(nv12_, lastTime_, key, encoder_->SaysHowCoarse() ? size_t(rate_.LargestFrame()) : SIZE_MAX, coarsest, repeats_ > 0);
    } catch (const winrt::hresult_error&) {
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
    Write(FrameMessage(lastTime_, size, key, data));
}

void FeedSender::EncoderFailed()
{
    encoder_ = nullptr;
    if (kind_ == H264Encoder::Kind::Any) kind_ = H264Encoder::Kind::Software;
    link_->needsKey = true;
    if (++encoderFailures_ < kMaxEncoderFailures) return;
    Goodbye(CloseReason::Codec);
    SwitchOff(L"This PC could not encode the picture.");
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

        const uint64_t end = GetTickCount64() + options_.goodbye;
        size_t at = 0;
        bool broken = false;
        while (at < rest.size() && !broken && GetTickCount64() < end) {
            const int sent = send(c.socket, reinterpret_cast<const char*>(rest.data()) + at, int(rest.size() - at), 0);
            if (sent >= 0) at += size_t(sent);
            else if (WSAGetLastError() == WSAEWOULDBLOCK) WaitForSingleObject(wake_.get(), 20);
            else broken = true;
        }
        // Not closed yet: with unread data TCP would reset the connection, and CLOSE could be lost.
        if (!broken) shutdown(c.socket, SD_SEND);
        while (!broken && GetTickCount64() < end) {
            const int got = recv(c.socket, reinterpret_cast<char*>(received_.data()), int(received_.size()), 0);
            if (got < 0 && WSAGetLastError() == WSAEWOULDBLOCK) WaitForSingleObject(wake_.get(), 20);
            else broken = got <= 0;
        }
        SetEvent(wake_.get()); // It may have been meant for others.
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

void FeedSender::Retry(std::wstring why)
{
    now_.state = SenderStatus::State::Retrying;
    now_.reason = std::move(why);
    connectAt_ = GetTickCount64() + options_.retry[std::min(failures_, options_.retry.size() - 1)];
    ++failures_;
}

void FeedSender::SwitchOff(std::wstring why)
{
    Leave();
    now_.state = SenderStatus::State::Off;
    now_.reason = std::move(why);
}

void FeedSender::Tell()
{
    const bool on = link_ && now_.state == SenderStatus::State::Connected;
    now_.link = on ? link_->link : Link::Unknown;
    now_.inUse = on && link_->wanted;
    {
        std::lock_guard hold(lock_);
        if (now_ == status_) return;
        status_ = now_;
    }
    changed_();
}

}
