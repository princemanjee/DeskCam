#include "core/feed_protocol.h"

#include <algorithm>

namespace deskcam {

namespace {
constexpr size_t kHeaderBytes = 8;
constexpr size_t kFrameHeadBytes = 16;
constexpr uint8_t kMagic[] = { 'D', 'C', 'A', 'M' };

void Need(bool ok, const char* error)
{
    if (!ok) throw ProtocolError(error);
}

uint64_t Number(const uint8_t* at, int bytes)
{
    uint64_t v = 0;
    while (bytes--) v = v << 8 | at[bytes];
    return v;
}
uint16_t U16(const uint8_t* at) { return uint16_t(Number(at, 2)); }

struct Limits { uint32_t min, max; };
Limits LengthOf(MessageType type)
{
    switch (type) {
    case MessageType::Hello:
    case MessageType::Camera: return { 8, 8 };
    case MessageType::Welcome:
    case MessageType::Close: return { 4, 4 };
    case MessageType::Frame: return { uint32_t(kFrameHeadBytes) + 5, kMaxFrameBody };
    default: return { 0, 0 };
    }
}

// Start codes have 3 or 4 bytes. Zero bytes after a unit belong to nothing.
std::vector<std::span<const uint8_t>> SplitAnnexB(std::span<const uint8_t> data)
{
    std::vector<size_t> starts;
    for (size_t i = 0; i + 2 < data.size(); ++i)
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            starts.push_back(i + 3);
            i += 2;
        }
    Need(!starts.empty() && (starts[0] == 3 || (starts[0] == 4 && data[0] == 0)), "start-code");
    std::vector<std::span<const uint8_t>> units;
    for (size_t n = 0; n < starts.size(); ++n) {
        size_t end = n + 1 < starts.size() ? starts[n + 1] - 3 : data.size();
        while (end > starts[n] && data[end - 1] == 0) --end;
        units.push_back(data.subspan(starts[n], end - starts[n]));
    }
    return units;
}

class BitReader {
public:
    explicit BitReader(std::span<const uint8_t> unit)
    {
        int zeros = 0;
        for (uint8_t b : unit) { // Without the 03 of every 00 00 03.
            if (zeros >= 2 && b == 3) {
                zeros = 0;
                continue;
            }
            zeros = b == 0 ? zeros + 1 : 0;
            raw_.push_back(b);
        }
    }
    uint32_t Bits(int n)
    {
        uint32_t v = 0;
        for (; n > 0; --n, ++at_) {
            Need(at_ / 8 < raw_.size(), "sps");
            v = v << 1 | (raw_[at_ / 8] >> (7 - at_ % 8) & 1);
        }
        return v;
    }
    uint32_t Golomb(uint32_t max)
    {
        int n = 0;
        while (Bits(1) == 0) Need(++n <= 16, "sps");
        const uint32_t v = (1u << n) - 1 + Bits(n);
        Need(v <= max, "sps");
        return v;
    }

private:
    std::vector<uint8_t> raw_;
    size_t at_ = 0;
};

// Refuses every sequence parameter set that is not plain 8 bit 4:2:0 in exactly this size.
void CheckSps(std::span<const uint8_t> unit, Size size)
{
    BitReader r(unit.subspan(1));
    const uint32_t profile = r.Bits(8);
    Need(profile == 66 || profile == 77 || profile == 100, "sps");
    r.Bits(16); // Constraint flags, level.
    r.Golomb(31);
    if (profile == 100) {
        Need(r.Golomb(3) == 1, "sps"); // 4:2:0
        r.Golomb(0);                   // Luma, 8 bit.
        r.Golomb(0);                   // Chroma, 8 bit.
        Need(r.Bits(1) == 0, "sps");   // Lossless.
        Need(r.Bits(1) == 0, "sps");   // Scaling matrix.
    }
    r.Golomb(12);
    const uint32_t order = r.Golomb(2);
    Need(order != 1, "sps");
    if (order == 0) r.Golomb(12);
    r.Golomb(16); // Reference frames.
    r.Bits(1);
    const uint32_t codedWidth = (r.Golomb(65534) + 1) * 16;
    const uint32_t codedHeight = (r.Golomb(65534) + 1) * 16;
    Need(r.Bits(1) == 1, "sps"); // Whole frames, not fields.
    r.Bits(1);
    uint32_t crop[4]{};
    if (r.Bits(1))
        for (auto& c : crop) c = r.Golomb(65534);
    r.Bits(1); // Is there a VUI; what is in it does not matter.
    // The coded size too: a small crop of a giant picture costs as much as the giant picture.
    Need(codedWidth == (size.width + 15) / 16 * 16 && codedHeight == (size.height + 15) / 16 * 16, "sps-size");
    Need(codedWidth == size.width + 2 * (crop[0] + crop[1]) && codedHeight == size.height + 2 * (crop[2] + crop[3]), "sps-size");
}

void Put(Bytes& out, uint64_t v, int bytes)
{
    for (; bytes > 0; --bytes, v >>= 8) out.push_back(uint8_t(v));
}

Bytes Header(MessageType type, size_t length)
{
    Bytes out;
    out.reserve(kHeaderBytes + length);
    Put(out, uint8_t(type), 4);
    Put(out, length, 4);
    return out;
}
}

bool IsFeedSize(Size s) { return s == Size{ 1280, 720 } || s == Size{ 1920, 1080 }; }

void CheckPicture(std::span<const uint8_t> data, bool key, Size size)
{
    const auto units = SplitAnnexB(data);
    for (const auto& u : units) {
        const int type = u.size() >= 2 && u[0] < 0x80 ? u[0] & 31 : 0;
        Need(type == 1 || (type >= 5 && type <= 9) || type == 12, "nal");
    }
    // Without the extras a key frame is 7 8 5 5..., any other frame 1 1...
    std::span<const uint8_t> sps;
    size_t n = 0;
    for (const auto& u : units) {
        const int type = u[0] & 31;
        if (type == 6 || type == 9 || type == 12) continue;
        Need(type == (!key ? 1 : n == 0 ? 7 : n == 1 ? 8 : 5), "key");
        if (type == 7) sps = u;
        ++n;
    }
    Need(n >= (key ? 3u : 1u), "key");
    if (key) CheckSps(sps, size);
}

void FeedReader::Append(std::span<const uint8_t> bytes)
{
    buffer_.erase(buffer_.begin(), buffer_.begin() + ptrdiff_t(at_));
    at_ = 0;
    buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

bool FeedReader::IsAllowed(uint8_t number) const
{
    using enum MessageType;
    const auto type = MessageType(number);
    if (last_ == Close) return false;
    if (side_ == Side::Receiver) {
        if (last_ != Hello) return type == Hello;
        return type == Ping || type == Close || (type == Frame && framesAllowed_);
    }
    if (type == Ping || type == Close) return true;
    switch (last_) {
    case Wait: return type == Welcome;
    case Welcome: return type == Camera;
    case Camera: return type == Camera || type == Key;
    default: return type == Wait || type == Welcome;
    }
}

std::optional<Message> FeedReader::Next()
{
    const size_t have = buffer_.size() - at_;
    if (have < kHeaderBytes) return std::nullopt;
    const uint8_t* header = buffer_.data() + at_;
    Need(IsAllowed(header[0]), "wrong-message");
    Need(!header[1] && !header[2] && !header[3], "reserved");
    Message m{ MessageType(header[0]) };
    const auto length = uint32_t(Number(header + 4, 4));
    const Limits limits = LengthOf(m.type);
    Need(length >= limits.min && length <= limits.max, "length");
    if (have - kHeaderBytes < length) return std::nullopt;

    const uint8_t* body = header + kHeaderBytes;
    at_ += kHeaderBytes + length;
    switch (m.type) {
    case MessageType::Hello:
        Need(std::equal(kMagic, kMagic + 4, body), "magic");
        m.version = U16(body + 4);
        Need(m.version == kFeedVersion, "version");
        Need(U16(body + 6) == 0, "reserved");
        break;
    case MessageType::Welcome:
        m.version = U16(body);
        Need(m.version == kFeedVersion, "version");
        Need(U16(body + 2) == 0, "reserved");
        break;
    case MessageType::Camera:
        m.size = { U16(body), U16(body + 2) };
        m.flag = body[4] == 1;
        Need(!body[5] && !body[6] && !body[7], "reserved");
        Need(body[4] <= 1, "value");
        Need(IsFeedSize(m.size), "size");
        break;
    case MessageType::Frame:
        m.time = Number(body, 8);
        m.size = { U16(body + 8), U16(body + 10) };
        m.flag = body[12] == 1;
        m.data = { body + kFrameHeadBytes, length - kFrameHeadBytes };
        Need(!body[13] && !body[14] && !body[15], "reserved");
        Need(body[12] <= 1, "value");
        Need(IsFeedSize(m.size), "size");
        Need(m.time < 1ull << 63 && (!lastTime_ || m.time > *lastTime_), "time");
        Need(m.flag || (lastTime_ && lastSize_ == m.size), "key");
        CheckPicture(m.data, m.flag, m.size);
        lastTime_ = m.time;
        lastSize_ = m.size;
        return m;
    case MessageType::Close:
        m.reason = U16(body);
        m.version = U16(body + 2);
        break;
    case MessageType::Wait:
        break;
    default:
        return m; // KEY and PING change nothing.
    }
    last_ = m.type;
    return m;
}

void FeedReader::End() const { Need(at_ == buffer_.size(), "cut-short"); }

Bytes HelloMessage()
{
    Bytes out = Header(MessageType::Hello, 8);
    out.insert(out.end(), kMagic, kMagic + 4);
    Put(out, kFeedVersion, 4);
    return out;
}

Bytes WelcomeMessage()
{
    Bytes out = Header(MessageType::Welcome, 4);
    Put(out, kFeedVersion, 4);
    return out;
}

Bytes CameraMessage(Size size, bool inUse)
{
    Bytes out = Header(MessageType::Camera, 8);
    Put(out, size.width, 2);
    Put(out, size.height, 2);
    Put(out, inUse, 4);
    return out;
}

Bytes FrameMessage(uint64_t time, Size size, bool key, std::span<const uint8_t> data)
{
    Bytes out = Header(MessageType::Frame, kFrameHeadBytes + data.size());
    Put(out, time, 8);
    Put(out, size.width, 2);
    Put(out, size.height, 2);
    Put(out, key, 4);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

Bytes CloseMessage(CloseReason reason)
{
    Bytes out = Header(MessageType::Close, 4);
    Put(out, uint16_t(reason), 2);
    Put(out, kFeedVersion, 2);
    return out;
}

Bytes WaitMessage() { return Header(MessageType::Wait, 0); }
Bytes KeyMessage() { return Header(MessageType::Key, 0); }
Bytes PingMessage() { return Header(MessageType::Ping, 0); }

}
