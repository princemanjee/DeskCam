// How many bits a second a sent picture may have: all that is asked for, until the link falls behind. Then what
// it carried meanwhile is its speed, and the picture gets well under that, because the encoder spends most of a
// second on one frame when all of the picture changes. A link that keeps up again gets more, step by step: a slow
// time of ten seconds must not leave the picture coarse for a minute.
// There are two sets of rules. The senders for Linux and Windows choose the new ones, which are also those of
// BitRate.swift on the Mac: they give the bits back sooner, measure a link that is full before a picture is skipped,
// and say how large one frame may be. They need an encoder that is told how coarse each picture is (coarseness.h).
// The rules of before are for one that keeps to the bit rate by itself and makes frames of any size: with the new
// ones such an encoder was a second late on a slow link. The sender for Windows falls back to them if the encoder of
// Windows cannot be told.
#pragma once
#include <cstdint>
#include <limits>
#include <optional>

namespace deskcam {

class BitRate {
public:
    enum class Rules { AsBefore, BackSoon };
    explicit BitRate(Rules rules = Rules::AsBefore) : rules_(rules) {}

    // most: for this size of picture, on a good link.
    uint32_t Bits(uint32_t most) const;

    // Bytes that may be on their way when the next picture is encoded. roundTrip is in seconds: what is on the
    // wire for so long is no delay of ours.
    uint64_t MayWait(double roundTrip) const;

    // With so many bytes on their way the link has had something to carry all the time, though no picture is
    // skipped yet. Less than MayWait.
    uint64_t MuchWaits(double roundTrip) const;

    // Bytes that one frame may have: what the link carries in a fifth of a second, and a link of which nothing is
    // known is taken for one of 4 Mbit/s, so 100 KB at most. A larger one makes the picture
    // late by itself, however empty the link is.
    uint64_t LargestFrame() const;

    // Call at every tick. seconds: on any clock that never goes back. delivered: bytes that arrived since the
    // start of the connection. behind: MayWait or more are on their way, so a picture has to be skipped now.
    // muchWaits: MuchWaits or more are; the rules of before take no notice of it. A sender that cannot tell leaves it
    // out, and its link is then measured
    // only while pictures are skipped.
    void Look(double seconds, uint64_t delivered, bool behind, bool muchWaits = false);

    // A frame was larger than a message may be.
    void HalveFrom(uint32_t bits);

    // The bytes are counted from 0 again. What is known of the link stays.
    void ConnectAgain();

private:
    struct Seen {
        double seconds;
        uint64_t delivered;
    };
    void LookAsBefore(double seconds, uint64_t delivered, bool behind);
    double Speed() const;
    double Room() const;
    void Forget();

    Rules rules_;
    double limit_ = std::numeric_limits<double>::infinity();
    std::optional<Seen> last_; // While the link is full.
    double busySeconds_ = 0, busyBytes_ = 0;
    bool skipped_ = false; // In that time a picture was skipped.
    double quiet_ = 0; // Seconds since the last byte, not yet in busySeconds_.
    std::optional<double> calmSince_, emptySince_;
    bool rising_ = false; // It got more, and has kept up since.
};

}
