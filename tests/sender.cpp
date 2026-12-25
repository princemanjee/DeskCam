#include "sender.h"

#include <ws2tcpip.h>
#include <mstcpip.h>
#include <iphlpapi.h>
#include <codecapi.h>
#include <mferror.h>
#include <strmif.h>
#include <wmcodecdsp.h>

#include <algorithm>
#include <cstring>

using winrt::check_hresult;
using winrt::com_ptr;

namespace deskcam::testing {

int ListeningPorts(DWORD process)
{
    int found = 0;
    const auto count = [&]<class Table>(ULONG family, Table*) {
        std::vector<BYTE> memory(64 * 1024);
        DWORD size = DWORD(memory.size());
        DWORD result;
        while ((result = GetExtendedTcpTable(memory.data(), &size, FALSE, family, TCP_TABLE_OWNER_PID_LISTENER, 0)) == ERROR_INSUFFICIENT_BUFFER)
            memory.resize(size);
        winrt::check_win32(result);
        const auto table = reinterpret_cast<const Table*>(memory.data());
        for (DWORD i = 0; i < table->dwNumEntries; ++i) found += table->table[i].dwOwningPid == process;
    };
    count(AF_INET, static_cast<MIB_TCPTABLE_OWNER_PID*>(nullptr));
    count(AF_INET6, static_cast<MIB_TCP6TABLE_OWNER_PID*>(nullptr));
    return found;
}

std::vector<uint8_t> Drawing(Size size, uint64_t frame)
{
    // BT.709, video range: red (230, 30, 30), green (30, 200, 30), blue (30, 30, 230), white (240, 240, 240).
    constexpr uint8_t colours[4][3] = { { 78, 108, 216 }, { 146, 70, 60 }, { 54, 216, 120 }, { 222, 128, 128 } };
    const uint32_t w = size.width, h = size.height, bar = uint32_t(frame * 8 % (w - 64)) & ~1u;
    std::vector<uint8_t> out(Nv12Bytes(size));
    const auto colour = [&](uint32_t x, uint32_t y, int part) -> uint8_t {
        if (x >= bar && x < bar + 64) return part ? 128 : 16;
        return colours[(x >= w / 2) + 2 * (y >= h / 2)][part];
    };
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) out[size_t(y) * w + x] = colour(x, y, 0);
    uint8_t* uv = out.data() + size_t(w) * h;
    for (uint32_t y = 0; y < h; y += 2)
        for (uint32_t x = 0; x < w; x += 2) {
            *uv++ = colour(x, y, 1);
            *uv++ = colour(x, y, 2);
        }
    return out;
}

// Encoder

Encoder::Encoder(Size size) : size_(size)
{
    transform_ = winrt::create_instance<IMFTransform>(CLSID_MSH264EncoderMFT, CLSCTX_INPROC_SERVER);
    const auto codec = transform_.as<ICodecAPI>();
    VARIANT v{};
    v.vt = VT_BOOL;
    v.boolVal = VARIANT_TRUE;
    check_hresult(codec->SetValue(&CODECAPI_AVLowLatencyMode, &v)); // One frame in, one out, and no B pictures.

    const auto type = [&](const GUID& subtype) {
        com_ptr<IMFMediaType> t;
        check_hresult(MFCreateMediaType(t.put()));
        check_hresult(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        check_hresult(t->SetGUID(MF_MT_SUBTYPE, subtype));
        check_hresult(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
        check_hresult(MFSetAttributeSize(t.get(), MF_MT_FRAME_SIZE, size.width, size.height));
        check_hresult(MFSetAttributeRatio(t.get(), MF_MT_FRAME_RATE, 30, 1));
        check_hresult(MFSetAttributeRatio(t.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
        return t;
    };
    const auto output = type(MFVideoFormat_H264);
    check_hresult(output->SetUINT32(MF_MT_AVG_BITRATE, 8'000'000));
    check_hresult(output->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main));
    check_hresult(transform_->SetOutputType(0, output.get(), 0));
    check_hresult(transform_->SetInputType(0, type(MFVideoFormat_NV12).get(), 0));
    check_hresult(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
    check_hresult(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
}

Bytes Encoder::Encode(const std::vector<uint8_t>& nv12, uint64_t frame, bool& key)
{
    com_ptr<IMFMediaBuffer> in;
    check_hresult(MFCreateMemoryBuffer(DWORD(nv12.size()), in.put()));
    BYTE* data = nullptr;
    check_hresult(in->Lock(&data, nullptr, nullptr));
    memcpy(data, nv12.data(), nv12.size());
    in->Unlock();
    in->SetCurrentLength(DWORD(nv12.size()));
    com_ptr<IMFSample> sample;
    check_hresult(MFCreateSample(sample.put()));
    check_hresult(sample->AddBuffer(in.get()));
    check_hresult(sample->SetSampleTime(LONGLONG(frame * 10'000'000 / 30)));
    check_hresult(sample->SetSampleDuration(10'000'000 / 30));
    check_hresult(transform_->ProcessInput(0, sample.get(), 0));

    MFT_OUTPUT_STREAM_INFO info{};
    check_hresult(transform_->GetOutputStreamInfo(0, &info));
    com_ptr<IMFSample> made;
    com_ptr<IMFMediaBuffer> out;
    check_hresult(MFCreateSample(made.put()));
    check_hresult(MFCreateMemoryBuffer(std::max<DWORD>(info.cbSize, kMaxFrameBody), out.put()));
    check_hresult(made->AddBuffer(out.get()));
    MFT_OUTPUT_DATA_BUFFER result{};
    result.pSample = made.get();
    DWORD status = 0, length = 0;
    check_hresult(transform_->ProcessOutput(0, 1, &result, &status));
    check_hresult(out->Lock(&data, nullptr, &length));
    Bytes bytes(data, data + length);
    out->Unlock();

    key = MFGetAttributeUINT32(made.get(), MFSampleExtension_CleanPoint, 0) != 0;
    if (key) {
        // Where the picture starts: the start code before the first unit of type 5. Some encoders write
        // what comes before it only once.
        size_t picture = 0, sps = bytes.size();
        for (size_t i = 0; i + 3 < bytes.size() && !picture; ++i)
            if (bytes[i] == 0 && bytes[i + 1] == 0 && bytes[i + 2] == 1) {
                const size_t start = i && bytes[i - 1] == 0 ? i - 1 : i;
                if ((bytes[i + 3] & 31) == 7) sps = start;
                if ((bytes[i + 3] & 31) == 5) picture = start;
            }
        if (sps < picture) parameters_.assign(bytes.begin() + sps, bytes.begin() + picture);
        else bytes.insert(bytes.begin(), parameters_.begin(), parameters_.end());
    }
    CheckPicture(bytes, key, size_); // A sender that breaks the rules would prove nothing.
    return bytes;
}

// Client

Client::Client(const std::string& address, uint16_t port)
{
    static const int started = [] { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data); }();
    (void)started;
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    if (inet_pton(AF_INET, address.c_str(), &to.sin_addr) != 1) return;
    socket_ = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    const BOOL noDelay = TRUE;
    const int sendBuffer = 256 * 1024;
    setsockopt(socket_, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
    setsockopt(socket_, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sendBuffer), sizeof(sendBuffer));
    if (to.sin_addr.s_addr == htonl(INADDR_LOOPBACK)) {
        // Windows tries a refused connection again for 2 seconds. On this PC the first answer is the answer.
        TCP_INITIAL_RTO_PARAMETERS once{ TCP_INITIAL_RTO_UNSPECIFIED_RTT, TCP_INITIAL_RTO_NO_SYN_RETRANSMISSIONS };
        DWORD bytes = 0;
        WSAIoctl(socket_, SIO_TCP_INITIAL_RTO, &once, sizeof(once), nullptr, 0, &bytes, nullptr, nullptr);
    }
    if (connect(socket_, reinterpret_cast<const sockaddr*>(&to), sizeof(to))) Close();
}

void Client::Send(const Bytes& bytes)
{
    for (size_t at = 0; at < bytes.size() && Connected();) {
        const int sent = send(socket_, reinterpret_cast<const char*>(bytes.data()) + at, int(bytes.size() - at), 0);
        if (sent <= 0) {
            ended_ = true;
            return;
        }
        at += size_t(sent);
    }
}

std::optional<Message> Client::Next(DWORD ms)
{
    const uint64_t end = GetTickCount64() + ms;
    while (Connected()) {
        if (const auto message = reader_.Next()) return message;
        if (ended_) return std::nullopt;
        const uint64_t now = GetTickCount64();
        WSAPOLLFD poll{ socket_, POLLRDNORM, 0 };
        if (WSAPoll(&poll, 1, now < end ? INT(end - now) : 0) <= 0) return std::nullopt;
        received_.resize(64 * 1024);
        const int got = recv(socket_, reinterpret_cast<char*>(received_.data()), int(received_.size()), 0);
        if (got <= 0) ended_ = true;
        else reader_.Append({ received_.data(), size_t(got) });
    }
    return std::nullopt;
}

bool Client::CanSend() const
{
    WSAPOLLFD poll{ socket_, POLLWRNORM, 0 };
    return WSAPoll(&poll, 1, 0) > 0 && (poll.revents & POLLWRNORM);
}

void Client::Finish() { shutdown(socket_, SD_SEND); }

void Client::Close()
{
    if (Connected()) closesocket(socket_);
    socket_ = INVALID_SOCKET;
}

void Client::Reset()
{
    const linger now{ 1, 0 };
    if (Connected()) setsockopt(socket_, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&now), sizeof(now));
    Close();
}

int SendDrawing(const std::string& address, uint16_t port, const std::atomic<bool>& stop, const std::function<void(const std::string&)>& say)
{
    Client client(address, port);
    if (!client.Connected()) {
        say("refused: nobody listens at " + address + ":" + std::to_string(port));
        return -1;
    }
    client.Send(HelloMessage());
    say("connected; sent HELLO");

    std::optional<Message> camera;
    std::unique_ptr<Encoder> encoder;
    uint64_t frame = 0, lastRead = GetTickCount64(), lastWrite = lastRead;
    LARGE_INTEGER unit;
    QueryPerformanceFrequency(&unit);
    const auto microseconds = [&] {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return uint64_t(t.QuadPart / unit.QuadPart * 1'000'000 + t.QuadPart % unit.QuadPart * 1'000'000 / unit.QuadPart);
    };
    uint64_t due = microseconds(), sentAt = 0;

    while (!stop) {
        const uint64_t clock = microseconds();
        while (const auto m = client.Next(clock < due ? DWORD((due - clock) / 1000) : 0)) {
            lastRead = GetTickCount64();
            if (m->type == MessageType::Wait) say("the owner is asked");
            if (m->type == MessageType::Welcome) say("let in");
            if (m->type == MessageType::Key) {
                say("asked for a key frame");
                encoder = nullptr;
            }
            if (m->type == MessageType::Camera) {
                say(std::string("camera ") + (m->flag ? "in use, " : "not in use, ") + std::to_string(m->size.width) + "x" + std::to_string(m->size.height));
                camera = m;
                encoder = nullptr; // A new encoder starts with a key frame.
            }
            if (m->type == MessageType::Close) {
                say("closed by the receiver, reason " + std::to_string(m->reason));
                return m->reason;
            }
            if (microseconds() >= due) break;
        }
        if (client.Ended()) {
            say("the connection was closed without a word");
            return -1;
        }
        const uint64_t now = GetTickCount64();
        if (now > lastRead + (camera ? 6000 : 15000)) {
            client.Send(CloseMessage(CloseReason::Silent));
            say("the receiver was silent for too long");
            return -1;
        }
        if (microseconds() < due) continue;
        due = std::max(due + 1'000'000 / 30, microseconds() - 1'000'000 / 30);
        if (camera && camera->flag && client.CanSend()) {
            if (!encoder) encoder = std::make_unique<Encoder>(camera->size);
            bool key = false;
            const Bytes data = encoder->Encode(Drawing(camera->size, frame), frame, key);
            ++frame;
            sentAt = std::max(sentAt + 1, microseconds());
            client.Send(FrameMessage(sentAt, camera->size, key, data));
            lastWrite = now;
        } else if (now >= lastWrite + 2000) {
            client.Send(PingMessage());
            lastWrite = now;
        }
    }
    client.Send(CloseMessage(CloseReason::SwitchedOff));
    say("stopped after " + std::to_string(frame) + " frames");
    return 0;
}

}
