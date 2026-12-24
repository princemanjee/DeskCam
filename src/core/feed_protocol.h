// The messages of docs/protocol.md, version 1. FeedReader makes the checks of section 8, in that
// order, before anything else sees a byte from the network.
#pragma once
#include "core/geometry.h"

#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace deskcam {

constexpr uint16_t kFeedVersion = 1;
constexpr uint16_t kFeedPort = 47653;
constexpr uint32_t kMaxFrameBody = 2 * 1024 * 1024;

enum class MessageType : uint8_t { None = 0, Hello, Wait, Welcome, Camera, Frame, Key, Ping, Close };

enum class CloseReason : uint16_t {
    SwitchedOff = 1, OtherVersion, NotApproved, NoAnswer, Busy, BadMessage, Silent, Codec, Sleep,
};

struct Message {
    MessageType type = MessageType::None;
    uint16_t version = 0;            // Hello, Welcome, Close
    Size size;                       // Camera, Frame
    bool flag = false;               // Camera: in use. Frame: key frame.
    uint64_t time = 0;               // Frame, microseconds
    std::span<const uint8_t> data;   // Frame, H.264. Good until the next Append.
    uint16_t reason = 0;             // Close
};

// what() is the name of the error in section 8.
struct ProtocolError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class FeedReader {
public:
    enum class Side { Receiver, Sender }; // Who reads.
    explicit FeedReader(Side side) : side_(side) {}

    // Until this is called a receiver takes a FRAME for a wrong message: it has not asked for one.
    void AllowFrames() { framesAllowed_ = true; }

    void Append(std::span<const uint8_t> bytes);
    // The next whole message, or nothing until more bytes come. Throws ProtocolError; the reader
    // is of no more use after that.
    std::optional<Message> Next();
    // The connection ended: an error when that was inside a message.
    void End() const;

private:
    bool IsAllowed(uint8_t type) const;

    const Side side_;
    bool framesAllowed_ = false;
    MessageType last_ = MessageType::None; // The last message that changed what may follow.
    std::optional<uint64_t> lastTime_;
    Size lastSize_;
    std::vector<uint8_t> buffer_;
    size_t at_ = 0; // Everything before it was handed out.
};

bool IsFeedSize(Size size);

// The checks on the H.264 of one frame. Throws ProtocolError.
void CheckPicture(std::span<const uint8_t> data, bool key, Size size);

using Bytes = std::vector<uint8_t>;
Bytes HelloMessage();
Bytes WaitMessage();
Bytes WelcomeMessage();
Bytes CameraMessage(Size size, bool inUse);
Bytes FrameMessage(uint64_t time, Size size, bool key, std::span<const uint8_t> data);
Bytes KeyMessage();
Bytes PingMessage();
Bytes CloseMessage(CloseReason reason);

}
