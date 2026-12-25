// How many bits a second a sent picture may have: all that is asked for, until the link falls behind. Then what
// it carried meanwhile is its speed, and the picture gets well under that, because the encoder spends most of a
// second on one frame when all of the picture changes. A link that keeps up again gets more, bit by bit.
// The same rules as BitRate.swift on the Mac.
#pragma once
#include <cstdint>
#include <limits>
#include <optional>

namespace deskcam {

class BitRate {
public:
    // most: for this size of picture, on a good link.
    uint32_t Bits(uint32_t most) const;

    // Bytes that may be on their way when the next picture is encoded. roundTrip is in seconds: what is on the
    // wire for so long is no delay of ours.
    uint64_t MayWait(double roundTrip) const;

    // Call at every tick. seconds: on any clock that never goes back. delivered: bytes that arrived since the
    // start of the connection. behind: a picture has to be skipped now.
    void Look(double seconds, uint64_t delivered, bool behind);

    // A frame was larger than a message may be.
    void HalveFrom(uint32_t bits);

    // The bytes are counted from 0 again. What is known of the link stays.
    void ConnectAgain();

private:
    struct Seen {
        double seconds;
        uint64_t delivered;
    };
    double limit_ = std::numeric_limits<double>::infinity();
    std::optional<Seen> last_; // While the link is behind.
    double busySeconds_ = 0, busyBytes_ = 0;
    double quiet_ = 0; // Seconds since the last byte, not yet in busySeconds_.
    std::optional<double> calmSince_;
};

}
