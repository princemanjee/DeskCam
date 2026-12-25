#include "sender.h"

#include <algorithm>
#include <arpa/inet.h>
#include <chrono>
#include <cstdlib>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdexcept>
#include <sys/socket.h>
#include <unistd.h>
#include <wels/codec_api.h>

namespace deskcam::testing {

namespace {
int64_t Microseconds()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

int64_t Milliseconds() { return Microseconds() / 1000; }

std::string NoTailscaleFile()
{
    const char* const folder = std::getenv("XDG_RUNTIME_DIR");
    return std::string(folder ? folder : "/tmp") + "/deskcam-test-no-tailscale";
}

std::vector<uint8_t> Drawing(Size size, uint64_t frame)
{
    // BT.709, video range: red (230, 30, 30), green (30, 200, 30), blue (30, 30, 230), white (240, 240, 240).
    constexpr uint8_t colours[4][3] = { { 78, 108, 216 }, { 146, 70, 60 }, { 54, 216, 120 }, { 222, 128, 128 } };
    const uint32_t w = size.width, h = size.height, bar = uint32_t(frame * kBarStep % (w - kBarWidth));
    std::vector<uint8_t> out(size_t(w) * h * 3 / 2);
    uint8_t* to = out.data();
    for (int plane = 0; plane < 3; ++plane) {
        const uint32_t part = plane ? 2 : 1;
        for (uint32_t y = 0; y < h; y += part)
            for (uint32_t x = 0; x < w; x += part)
                *to++ = x >= bar && x < bar + kBarWidth ? (plane ? 128 : 16) : colours[(x >= w / 2) + 2 * (y >= h / 2)][plane];
    }
    return out;
}

// Encoder

void Encoder::End::operator()(ISVCEncoder* encoder) const
{
    encoder->Uninitialize();
    WelsDestroySVCEncoder(encoder);
}

Encoder::Encoder(Size size, Profile profile) : size_(size)
{
    ISVCEncoder* made = nullptr;
    if (WelsCreateSVCEncoder(&made) || !made) throw std::runtime_error("no H.264 encoder");
    encoder_.reset(made);
    int quiet = WELS_LOG_QUIET;
    made->SetOption(ENCODER_OPTION_TRACE_LEVEL, &quiet);
    SEncParamExt how{};
    made->GetDefaultParams(&how);
    how.iUsageType = CAMERA_VIDEO_REAL_TIME;
    how.iPicWidth = int(size.width), how.iPicHeight = int(size.height);
    how.iTargetBitrate = 8'000'000;
    how.iRCMode = RC_BITRATE_MODE;
    how.fMaxFrameRate = 30;
    how.uiIntraPeriod = 0;
    how.eSpsPpsIdStrategy = CONSTANT_ID;
    how.iEntropyCodingModeFlag = profile == Profile::Baseline ? 0 : 1;
    how.bEnableFrameSkip = false;
    how.bEnableSceneChangeDetect = false;
    how.iMultipleThreadIdc = 1;
    auto& layer = how.sSpatialLayers[0];
    layer.iVideoWidth = how.iPicWidth, layer.iVideoHeight = how.iPicHeight;
    layer.fFrameRate = 30;
    layer.iSpatialBitrate = how.iTargetBitrate;
    layer.uiProfileIdc = EProfileIdc(profile);
    layer.sSliceArgument.uiSliceMode = SM_SINGLE_SLICE;
    if (made->InitializeExt(&how)) throw std::runtime_error("the H.264 encoder does not start");
}

Bytes Encoder::Encode(const std::vector<uint8_t>& i420, uint64_t frame, bool& key)
{
    const int width = int(size_.width), height = int(size_.height);
    uint8_t* const y = const_cast<uint8_t*>(i420.data());
    SSourcePicture picture{};
    picture.iColorFormat = videoFormatI420;
    picture.iPicWidth = width, picture.iPicHeight = height;
    picture.iStride[0] = width, picture.iStride[1] = picture.iStride[2] = width / 2;
    picture.pData[0] = y, picture.pData[1] = y + width * height, picture.pData[2] = picture.pData[1] + width * height / 4;
    picture.uiTimeStamp = static_cast<long long>(frame * 1000 / 30);
    SFrameBSInfo made{};
    if (encoder_->EncodeFrame(&picture, &made)) throw std::runtime_error("the picture cannot be encoded");
    Bytes bytes;
    for (int i = 0; i < made.iLayerNum; ++i) {
        const auto& layer = made.sLayerInfo[i];
        int length = 0;
        for (int n = 0; n < layer.iNalCount; ++n) length += layer.pNalLengthInByte[n];
        bytes.insert(bytes.end(), layer.pBsBuf, layer.pBsBuf + length);
    }
    key = made.eFrameType == videoFrameTypeIDR;
    CheckPicture(bytes, key, size_); // A sender that breaks the rules would prove nothing.
    return bytes;
}

// Client

Client::Client(const std::string& address, uint16_t port)
{
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    if (inet_pton(AF_INET, address.c_str(), &to.sin_addr) != 1) return;
    socket_ = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const int noDelay = 1, sendBuffer = 256 * 1024;
    setsockopt(socket_, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof noDelay);
    setsockopt(socket_, SOL_SOCKET, SO_SNDBUF, &sendBuffer, sizeof sendBuffer);
    if (connect(socket_, reinterpret_cast<const sockaddr*>(&to), sizeof to)) Close();
}

void Client::Send(const Bytes& bytes)
{
    for (size_t at = 0; at < bytes.size() && Connected();) {
        const ssize_t sent = send(socket_, bytes.data() + at, bytes.size() - at, MSG_NOSIGNAL);
        if (sent <= 0) {
            ended_ = true;
            return;
        }
        at += size_t(sent);
    }
}

std::optional<Message> Client::Next(int64_t ms)
{
    const int64_t end = Milliseconds() + ms;
    while (Connected()) {
        if (const auto message = reader_.Next()) return message;
        if (ended_) return std::nullopt;
        pollfd p{ socket_, POLLIN, 0 };
        if (poll(&p, 1, int(std::max<int64_t>(end - Milliseconds(), 0))) <= 0) return std::nullopt;
        received_.resize(64 * 1024);
        const ssize_t got = recv(socket_, received_.data(), received_.size(), 0);
        if (got <= 0) ended_ = true;
        else reader_.Append({ received_.data(), size_t(got) });
    }
    return std::nullopt;
}

bool Client::CanSend() const
{
    pollfd p{ socket_, POLLOUT, 0 };
    return poll(&p, 1, 0) > 0 && (p.revents & POLLOUT);
}

void Client::Finish() { shutdown(socket_, SHUT_WR); }

void Client::Close()
{
    if (Connected()) close(socket_);
    socket_ = -1;
}

void Client::Reset()
{
    const linger now{ 1, 0 };
    if (Connected()) setsockopt(socket_, SOL_SOCKET, SO_LINGER, &now, sizeof now);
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
    uint64_t frame = 0;
    int64_t lastRead = Milliseconds(), lastWrite = lastRead, due = Microseconds(), sentAt = 0;
    while (!stop) {
        while (const auto m = client.Next(std::max<int64_t>(due - Microseconds(), 0) / 1000)) {
            lastRead = Milliseconds();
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
            if (Microseconds() >= due) break;
        }
        if (client.Ended()) {
            say("the connection was closed without a word");
            return -1;
        }
        const int64_t now = Milliseconds();
        if (now > lastRead + (camera ? 6000 : 15000)) {
            client.Send(CloseMessage(CloseReason::Silent));
            say("the receiver was silent for too long");
            return -1;
        }
        if (Microseconds() < due) continue;
        due = std::max(due + 1'000'000 / 30, Microseconds() - 1'000'000 / 30);
        if (camera && camera->flag && client.CanSend()) {
            if (!encoder) encoder = std::make_unique<Encoder>(camera->size);
            bool key = false;
            const Bytes data = encoder->Encode(Drawing(camera->size, frame), frame, key);
            ++frame;
            sentAt = std::max(sentAt + 1, Microseconds());
            client.Send(FrameMessage(uint64_t(sentAt), camera->size, key, data));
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
