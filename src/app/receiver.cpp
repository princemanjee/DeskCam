#include "app/receiver.h"

#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>

#include <algorithm>
#include <chrono>

namespace deskcam {

namespace {
constexpr DWORD kTickMs = 250;             // How often to look at the clock when nothing happens.
constexpr DWORD kLatePictureMs = 5;       // The same, while the decoder owes a picture.
constexpr uint64_t kAddressEveryMs = 3000; // How often to look for our address, or whether it is still there.
constexpr uint64_t kDrainMs = 1000;        // After CLOSE.
constexpr uint64_t kKeyEveryMs = 1000;
constexpr size_t kMaxConnections = 8;      // All but one are strangers or late.
constexpr size_t kReadAtOnce = 64 * 1024;
constexpr int kReadsInARow = 64;
constexpr int kMaxFailures = 3;
constexpr int kMaxWithoutPicture = 10; // Frames that give neither a picture nor an error: a failure too.

template <class T>
bool IsReady(const std::future<T>& f)
{
    return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

winrt::handle NewEvent(bool staysSet)
{
    return winrt::handle{ winrt::check_pointer(CreateEventW(nullptr, staysSet, FALSE, nullptr)) };
}

bool HasAddress(const std::string& ipv4)
{
    in_addr wanted{};
    inet_pton(AF_INET, ipv4.c_str(), &wanted);
    MIB_UNICASTIPADDRESS_TABLE* table = nullptr;
    if (GetUnicastIpAddressTable(AF_INET, &table)) return true; // Not known; the identity check still guards.
    const bool found = std::any_of(table->Table, table->Table + table->NumEntries,
        [&](const MIB_UNICASTIPADDRESS_ROW& row) { return row.Address.Ipv4.sin_addr.s_addr == wanted.s_addr; });
    FreeMibTable(table);
    return found;
}

std::wstring WhyRefused(const std::string& refusal)
{
    if (refusal == "tailscale-off") return L"Tailscale did not answer, so a connection was refused.";
    if (refusal == "self-tagged") return L"This PC has a Tailscale tag, so it belongs to no user and refuses every connection.";
    if (refusal == "this-machine") return L"A connection from this PC itself was refused.";
    if (refusal == "tagged") return L"A connection was refused: that machine has a Tailscale tag.";
    if (refusal == "shared") return L"A connection was refused: that machine is shared by somebody else.";
    if (refusal == "other-user") return L"A connection was refused: that machine is of another Tailscale user.";
    return L"A connection was refused: Tailscale does not know who it is.";
}

std::wstring WhySenderClosed(uint16_t reason, const std::wstring& name)
{
    switch (CloseReason(reason)) {
    case CloseReason::SwitchedOff: return name + L" stopped sending.";
    case CloseReason::OtherVersion: return name + L" has another version of DeskCam.";
    case CloseReason::BadMessage: return name + L" did not understand this PC.";
    case CloseReason::Silent: return name + L" heard nothing from this PC for too long.";
    case CloseReason::Codec: return name + L" could not encode its picture.";
    case CloseReason::Sleep: return name + L" went to sleep.";
    default: return name + L" ended the connection (reason " + std::to_wstring(reason) + L").";
    }
}
}

std::wstring ShownName(const std::string& utf8)
{
    std::wstring out;
    for (wchar_t c : winrt::to_hstring(utf8)) {
        // Control characters, and those that turn the direction of the text around.
        const bool plain = c >= 0x20 && !(c >= 0x7F && c < 0xA0) && !(c >= 0x200B && c <= 0x200F)
            && !(c >= 0x2028 && c <= 0x202E) && !(c >= 0x2060 && c <= 0x206F) && c != 0xFEFF;
        if (plain) out += c;
    }
    if (out.size() > 40) out = out.substr(0, 39) + L"\u2026";
    return out.empty() ? L"A machine without a name" : out;
}

std::vector<std::wstring> StatusLines(const ReceiverStatus& s)
{
    using enum ReceiverStatus::State;
    std::vector<std::wstring> lines;
    switch (s.state) {
    case Starting: lines = { L"Starting to receive" }; break;
    case Off: lines = { L"Cannot receive now" }; break;
    case Waiting: lines = { L"Waiting for one of your machines" }; break;
    case Asking: lines = { s.name + L" asks to send its picture" }; break;
    case Connected:
        lines = { (s.inUse ? L"Receiving from " : L"Connected to ") + s.name
            + (s.link == Link::Direct ? L" (direct)" : s.link == Link::Relayed ? L" (relayed, slower)" : L"") };
        if (!s.inUse) lines.push_back(L"No app uses the camera");
        break;
    }
    if (!s.reason.empty() && s.state != Connected) lines.push_back(L"Black: " + s.reason);
    return lines;
}

Receiver::Receiver(ReceiverOptions options, Machines machines, Feed& feed, std::function<void()> changed)
    : options_(std::move(options)), machines_(std::move(machines)), feed_(feed), changed_(std::move(changed)),
      wake_(NewEvent(false)), cancel_(NewEvent(true)), received_(kReadAtOnce)
{
    WSADATA data;
    winrt::check_win32(WSAStartup(MAKEWORD(2, 2), &data));
    feed_.Black();
    thread_ = std::jthread([this](std::stop_token stop) { Run(stop); });
}

Receiver::~Receiver()
{
    thread_.request_stop();
    SetEvent(wake_.get());
    thread_.join();
    WSACleanup();
}

ReceiverStatus Receiver::Status() const
{
    std::lock_guard hold(lock_);
    return status_;
}

void Receiver::Do(std::function<void(uint64_t)> work)
{
    {
        std::lock_guard hold(lock_);
        todo_.push_back(std::move(work));
    }
    SetEvent(wake_.get());
}

void Receiver::Answer(uint64_t question, bool allow)
{
    Do([this, question, allow](uint64_t now) {
        for (auto& c : connections_) {
            if (c.stage != Stage::Asking || c.question != question) continue;
            if (!allow) {
                refused_.insert(c.who.who.id);
                Close(c, CloseReason::NotApproved, L"You refused " + ShownName(c.who.who.name) + L".", now);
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
    Do([this, id](uint64_t now) {
        Connection* c = Current();
        if (c && c->stage == Stage::Live && c->who.who.id == id)
            Close(*c, CloseReason::NotApproved, L"You removed " + ShownName(c->who.who.name) + L".", now);
    });
}

void Receiver::Sleep()
{
    const auto done = std::make_shared<winrt::handle>(NewEvent(true));
    Do([this, done](uint64_t now) {
        CloseAll(CloseReason::Sleep, L"This PC went to sleep.", now);
        SetEvent(done->get());
    });
    WaitForSingleObject(done->get(), 500);
}

void Receiver::Wake()
{
    Do([this](uint64_t now) {
        lookAt_ = now;
        for (auto& c : connections_) c.recheckAt = now;
    });
}

void Receiver::Run(std::stop_token stop)
{
    winrt::init_apartment();
    const HANDLE events[] = { wake_.get(), feed_.CameraChanged() };
    while (!stop.stop_requested()) {
        Work(GetTickCount64());
        Tell();
        const Connection* c = Current();
        WaitForMultipleObjects(2, events, FALSE, c && c->withoutPicture ? kLatePictureMs : kTickMs);
    }

    SetEvent(cancel_.get());
    if (listener_ != INVALID_SOCKET) closesocket(listener_);
    CloseAll(CloseReason::SwitchedOff, L"", GetTickCount64());
    while (!connections_.empty()) {
        for (auto& c : connections_) Step(c, GetTickCount64());
        connections_.remove_if([](const Connection& c) { return c.gone; });
        if (!connections_.empty()) WaitForSingleObject(wake_.get(), 20);
    }
    feed_.Black();
    winrt::uninit_apartment();
}

void Receiver::Work(uint64_t now)
{
    std::vector<std::function<void(uint64_t)>> todo;
    {
        std::lock_guard hold(lock_);
        todo.swap(todo_);
    }
    for (const auto& work : todo) work(now);

    Listen(now);
    Accept(now);
    for (auto& c : connections_) {
        try {
            Step(c, now);
        } catch (...) { // Out of memory, or the like. One connection must not take the app with it.
            Drop(c, L"The connection failed: " + std::wstring(winrt::to_message()));
        }
    }
    for (auto& c : connections_)
        if (c.gone && c.check.valid()) leftover_.push_back(std::move(c.check));
    connections_.remove_if([](const Connection& c) { return c.gone; });
    std::erase_if(leftover_, [](const auto& f) { return IsReady(f); });
}

// Listening

void Receiver::Listen(uint64_t now)
{
    if (listener_ != INVALID_SOCKET) {
        if (now < lookAt_ || options_.loopback) return;
        lookAt_ = now + kAddressEveryMs;
        if (!HasAddress(ownAddress_)) StopListening(L"Tailscale is not running or not connected.");
        return;
    }
    if (!lookup_.valid()) {
        if (now < lookAt_) return;
        lookup_ = std::async(std::launch::async, [this] {
            std::string address = "127.0.0.1";
            if (!options_.loopback) {
                const auto status = Ask(L"status --json");
                address = status ? OwnAddress(*status) : "";
            }
            SetEvent(wake_.get());
            return address;
        });
    }
    if (!IsReady(lookup_)) return;
    ownAddress_ = lookup_.get();
    lookAt_ = now + kAddressEveryMs;
    if (ownAddress_.empty()) return StopListening(L"Tailscale is not running or not connected.");

    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons(options_.port);
    inet_pton(AF_INET, ownAddress_.c_str(), &at.sin_addr);
    const BOOL alone = TRUE;
    listener_ = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    if (listener_ == INVALID_SOCKET
        || setsockopt(listener_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&alone), sizeof(alone))
        || bind(listener_, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) || listen(listener_, 4)
        || WSAEventSelect(listener_, wake_.get(), FD_ACCEPT)) {
        const int error = WSAGetLastError();
        return StopListening(error == WSAEADDRINUSE || error == WSAEACCES
            ? L"Another program uses port " + std::to_wstring(options_.port) + L"."
            : L"Windows did not let DeskCam listen (" + std::to_wstring(error) + L").");
    }
    offReason_.clear();
}

void Receiver::StopListening(std::wstring why)
{
    if (listener_ != INVALID_SOCKET) closesocket(listener_);
    listener_ = INVALID_SOCKET;
    offReason_ = std::move(why);
    for (auto& c : connections_) Drop(c, offReason_);
}

void Receiver::Accept(uint64_t now)
{
    while (listener_ != INVALID_SOCKET) {
        sockaddr_in from{};
        int size = sizeof(from);
        const SOCKET s = accept(listener_, reinterpret_cast<sockaddr*>(&from), &size);
        if (s == INVALID_SOCKET) return;
        if (connections_.size() >= kMaxConnections) {
            closesocket(s);
            continue;
        }
        auto& c = connections_.emplace_back();
        c.socket = s;
        const BOOL noDelay = TRUE;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
        SetHandleInformation(reinterpret_cast<HANDLE>(s), HANDLE_FLAG_INHERIT, 0);
        WSAEventSelect(s, wake_.get(), FD_READ | FD_CLOSE);
        char text[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &from.sin_addr, text, sizeof(text));
        c.address = text;
        c.port = ntohs(from.sin_port);
        c.connectedAt = now;
        c.check = StartCheck(c);
    }
}

// Who is it?

std::optional<Json> Receiver::Ask(const std::wstring& arguments) const
{
    const auto answer = options_.tailscale(arguments, cancel_.get());
    return answer ? Json::Parse(*answer) : std::nullopt;
}

std::future<Receiver::Checked> Receiver::StartCheck(const Connection& c)
{
    return std::async(std::launch::async, [this, address = c.address, port = c.port] {
        Checked checked;
        try {
            const Json status = Ask(L"status --json").value_or(Json{});
            const Json whois = Ask(L"whois --json --proto tcp " + std::wstring(address.begin(), address.end()) + L":"
                + std::to_wstring(port)).value_or(Json{});
            checked.who = Identify(address, status, whois);
            if (checked.who) checked.link = LinkTo(checked.who.id, status);
        } catch (...) {
            checked = {};
            checked.who.refusal = "unknown";
        }
        SetEvent(wake_.get());
        return checked;
    });
}

void Receiver::FinishCheck(Connection& c, uint64_t now)
{
    Checked checked = c.check.get();
    if (c.stage == Stage::Closing) return;
    if (c.stage != Stage::Checking) {
        if (!checked.who || checked.who.id != c.who.who.id || checked.who.userId != c.who.who.userId)
            return Drop(c, L"Tailscale no longer says that " + ShownName(c.who.who.name) + L" is yours.");
        c.who.link = checked.link;
        c.recheckAt = now + options_.recheck;
        return;
    }
    if (!checked.who) return Drop(c, WhyRefused(checked.who.refusal));
    if (Connection* old = Current()) {
        if (old->who.who.id != checked.who.id) return Close(c, CloseReason::Busy, L"", now);
        // After a break in the network it is back before we noticed that the old connection is dead.
        Close(*old, CloseReason::Busy, ShownName(checked.who.name) + L" connected again.", now);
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

void Receiver::Step(Connection& c, uint64_t now)
{
    if (c.gone) return;
    if (IsReady(c.check)) FinishCheck(c, now);
    if (c.gone || c.stage == Stage::Checking) return;
    Read(c, now);
    if (!c.gone) KeepTime(c, now);
}

void Receiver::Read(Connection& c, uint64_t now)
{
    for (int i = 0; i < kReadsInARow && !c.gone; ++i) {
        const int got = recv(c.socket, reinterpret_cast<char*>(received_.data()), int(received_.size()), 0);
        if (got < 0 && WSAGetLastError() == WSAEWOULDBLOCK) return;
        if (c.stage == Stage::Closing) { // Whatever still comes is thrown away.
            c.gone = got <= 0;
            continue;
        }
        const std::wstring lost = c.stage == Stage::Hello ? L"" : L"The connection to " + ShownName(c.who.who.name) + L" was lost.";
        if (got <= 0) return Drop(c, lost);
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
            const std::wstring why = error == "version"
                ? ShownName(c.who.who.name) + L" has another version of DeskCam."
                : ShownName(c.who.who.name) + L" sent something that breaks the rules (" + std::wstring(error.begin(), error.end()) + L").";
            if (error == "version") Close(c, CloseReason::OtherVersion, why, now);
            else if (c.stage == Stage::Hello) Drop(c, why);
            else Close(c, CloseReason::BadMessage, why, now);
        }
    }
    SetEvent(wake_.get()); // There may be more; the others get their turn first.
}

void Receiver::Handle(Connection& c, const Message& m, uint64_t now)
{
    switch (m.type) {
    case MessageType::Hello: {
        const Identity& who = c.who.who;
        if (refused_.contains(who.id))
            return Close(c, CloseReason::NotApproved, ShownName(who.name) + L" asked again after you refused it.", now);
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

void Receiver::Admit(Connection& c, uint64_t now)
{
    c.stage = Stage::Live;
    reason_.clear();
    Send(c, WelcomeMessage(), now);
    // CAMERA follows in KeepTime, as at every later change.
}

void Receiver::Frame(Connection& c, const Message& m, uint64_t now)
{
    const CameraUse wanted = *c.sentCamera; // A frame is only allowed after it was sent.
    if (!wanted.inUse || m.size != wanted.size) {
        c.waitForKey = true;
        return;
    }
    if (c.waitForKey && !m.flag) return;
    c.waitForKey = c.askForKey = false;
    TakePicture(c, &m, now);
}

// From a new frame or, without one, the picture that was not ready after the last.
void Receiver::TakePicture(Connection& c, const Message* frame, uint64_t now)
{
    try {
        if (!c.decoder) c.decoder = std::make_unique<H264Decoder>(c.sentCamera->size);
        if (frame ? c.decoder->Decode(frame->data, frame->time, nv12_) : c.decoder->TakeLate(nv12_)) {
            c.failures = c.withoutPicture = 0;
            feed_.Show(c.sentCamera->size, nv12_);
            return;
        }
        if (!frame || ++c.withoutPicture < kMaxWithoutPicture) return;
    } catch (const winrt::hresult_error&) {
    }
    ++c.failures;
    c.withoutPicture = 0;
    c.decoder = nullptr;
    c.waitForKey = c.askForKey = true;
    if (c.failures >= kMaxFailures)
        Close(c, CloseReason::Codec, L"The picture of " + ShownName(c.who.who.name) + L" could not be decoded.", now);
}

void Receiver::KeepTime(Connection& c, uint64_t now)
{
    const std::wstring name = ShownName(c.who.who.name);
    if (c.stage == Stage::Closing) {
        c.gone = now >= c.closingUntil;
        return;
    }
    if (c.stage == Stage::Hello) {
        if (now >= c.connectedAt + options_.hello) Drop(c, name + L" connected but said nothing.");
        return;
    }
    if (now >= c.lastRead + options_.silence)
        return Close(c, CloseReason::Silent, name + L" was silent for too long.", now);
    if (c.stage == Stage::Asking && now >= c.askedAt + options_.approval)
        return Close(c, CloseReason::NoAnswer, L"Nobody answered whether " + name + L" may send its picture.", now);

    if (c.stage == Stage::Live) {
        const CameraUse camera = feed_.Camera();
        if (c.sentCamera != camera) {
            c.sentCamera = camera;
            c.decoder = nullptr;
            c.withoutPicture = 0;
            c.waitForKey = true;
            c.askForKey = false;
            if (camera.inUse) c.reader.AllowFrames();
            feed_.Black(); // The next app must not see the picture of before.
            Send(c, CameraMessage(camera.size, camera.inUse), now);
        } else if (c.askForKey && now >= c.keyAskedAt + kKeyEveryMs) {
            c.askForKey = false;
            c.keyAskedAt = now;
            Send(c, KeyMessage(), now);
        }
        if (c.withoutPicture) TakePicture(c, nullptr, now);
        if (c.gone || c.stage != Stage::Live) return;
    }
    if (!c.gone && now >= c.lastWrite + options_.ping) Send(c, PingMessage(), now);
    if (!c.gone && !c.check.valid() && now >= c.recheckAt) c.check = StartCheck(c);
}

void Receiver::Send(Connection& c, const Bytes& message, uint64_t now)
{
    // These are a few bytes each. If they do not fit, the other side has read nothing for very long.
    const int sent = send(c.socket, reinterpret_cast<const char*>(message.data()), int(message.size()), 0);
    if (sent != int(message.size())) return Drop(c, L"The connection to " + ShownName(c.who.who.name) + L" was lost.");
    c.lastWrite = now;
}

void Receiver::Close(Connection& c, CloseReason reason, std::wstring why, uint64_t now)
{
    Send(c, CloseMessage(reason), now);
    if (!c.gone) shutdown(c.socket, SD_SEND);
    Ended(c, std::move(why));
    c.stage = Stage::Closing;
    c.closingUntil = now + kDrainMs;
}

void Receiver::Drop(Connection& c, std::wstring why)
{
    if (c.gone) return;
    c.gone = true;
    Ended(c, std::move(why));
}

// From here on this connection has no say.
void Receiver::Ended(Connection& c, std::wstring why)
{
    if (c.stage == Stage::Closing) return;
    c.decoder = nullptr;
    if (c.stage == Stage::Live) feed_.Black();
    // A stranger must not hide why the picture of a known machine ended.
    const bool stranger = c.stage == Stage::Checking;
    if (why.empty() || (stranger && !reason_.empty() && !reasonOfStranger_)) return;
    reason_ = std::move(why);
    reasonOfStranger_ = stranger;
}

void Receiver::CloseAll(CloseReason reason, const std::wstring& why, uint64_t now)
{
    for (auto& c : connections_) {
        if (c.stage == Stage::Asking || c.stage == Stage::Live) Close(c, reason, why, now);
        else if (c.stage != Stage::Closing) Drop(c, L"");
    }
}

void Receiver::Tell()
{
    ReceiverStatus s;
    if (const Connection* c = Current(); c && c->stage != Stage::Hello) {
        s.state = c->stage == Stage::Live ? ReceiverStatus::State::Connected : ReceiverStatus::State::Asking;
        s.name = ShownName(c->who.who.name);
        s.question = c->stage == Stage::Asking ? c->question : 0;
        s.link = c->who.link;
        s.inUse = feed_.Camera().inUse;
    } else if (listener_ != INVALID_SOCKET) {
        s.state = ReceiverStatus::State::Waiting;
    } else if (!offReason_.empty()) {
        s.state = ReceiverStatus::State::Off;
    }
    s.reason = s.state == ReceiverStatus::State::Off ? offReason_ : reason_;
    {
        std::lock_guard hold(lock_);
        if (s == status_) return;
        status_ = std::move(s);
    }
    changed_();
}

}
