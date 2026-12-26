#include "core/bit_rate.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace deskcam {

namespace {
constexpr double kFull = 10'000'000;
constexpr double kLeast = 250'000;
constexpr double kShare = 0.6;      // Of the link.
constexpr double kEnough = 0.3;     // Seconds of a full link before it counts.
constexpr double kForget = 1;       // Seconds of an empty link after which the full ones before say nothing.
constexpr double kCalm = 1;         // Seconds of keeping up before it gets more,
constexpr double kCalmBefore = 3;   // The same by the rules of before, and then a quarter more each time.
constexpr double kStep = 0.5;       // and from one step to the next.
constexpr double kMore = 1.5;       // Times as much with each step.
constexpr double kStandstill = 0.5; // Seconds without a byte are a break and not a speed.
constexpr double kFrame = 0.2;      // Seconds that one frame may take on the link.
constexpr double kGlance = 0.06;    // Seconds of a full link that say enough for that.
constexpr double kTaken = 500'000;  // Bytes a second that a link is taken to carry for one frame, at most.
constexpr double kLeastFrame = 16 * 1024;
constexpr double kMostWaiting = 64 * 1024, kLeastWaiting = 8 * 1024;
}

uint32_t BitRate::Bits(uint32_t most) const { return uint32_t(std::min(double(most), limit_)); }

// Bytes a second that the link is taken to carry.
double BitRate::Speed() const { return (std::isfinite(limit_) ? limit_ / kShare : kFull) / 8; }

// Bytes that may wait beside those that are on the wire.
double BitRate::Room() const { return std::isfinite(limit_) ? std::clamp(Speed() * 0.06, kLeastWaiting, kMostWaiting) : kMostWaiting; }

uint64_t BitRate::MayWait(double roundTrip) const { return uint64_t(Room() + Speed() * roundTrip); }

uint64_t BitRate::MuchWaits(double roundTrip) const { return uint64_t(Room() / 2 + Speed() * roundTrip); }

uint64_t BitRate::LargestFrame() const
{
    // A link of which nothing is known may have got slow since it last had much to carry, so a frame is never more
    // than a link of 4 Mbit/s carries in that time.
    double speed = std::min(Speed(), kTaken);
    // A link that has just fallen behind is slower than was thought. How slow is not settled yet, but a frame is
    // sent now.
    if (skipped_ && busySeconds_ >= kGlance) speed = std::min(speed, busyBytes_ / busySeconds_);
    return uint64_t(std::max(speed * kFrame, kLeastFrame));
}

// The rules of before, as they were: for an encoder that keeps to the bit rate by itself.
void BitRate::LookAsBefore(double seconds, uint64_t delivered, bool behind)
{
    if (!behind) {
        last_.reset();
        quiet_ = 0;
        if (!std::isfinite(limit_)) return;
        if (!calmSince_) calmSince_ = seconds;
        if (seconds - *calmSince_ < kCalmBefore) return;
        busySeconds_ = busyBytes_ = 0;
        calmSince_ = seconds;
        limit_ *= 1.25;
        if (limit_ >= kFull) limit_ = std::numeric_limits<double>::infinity();
        return;
    }
    calmSince_.reset();
    const auto before = std::exchange(last_, Seen{ seconds, delivered });
    if (!before) return;
    quiet_ += seconds - before->seconds;
    if (delivered <= before->delivered) return;
    if (quiet_ < kStandstill) {
        busySeconds_ += quiet_;
        busyBytes_ += double(delivered - before->delivered);
    }
    quiet_ = 0;
    if (busySeconds_ < kEnough) return;
    limit_ = std::min(limit_, std::max(kLeast, busyBytes_ * 8 / busySeconds_ * kShare));
    busySeconds_ = busyBytes_ = 0;
}

void BitRate::Look(double seconds, uint64_t delivered, bool behind, bool muchWaits)
{
    if (rules_ == Rules::AsBefore) return LookAsBefore(seconds, delivered, behind);
    if (behind) {
        calmSince_.reset();
        rising_ = false;
    } else if (std::isfinite(limit_)) {
        // It keeps up, also while much waits: with few bits a second, one frame of the usual size is much.
        if (!calmSince_) calmSince_ = seconds;
        if (seconds - *calmSince_ >= (rising_ ? kStep : kCalm)) {
            Forget();
            calmSince_ = seconds;
            rising_ = true;
            limit_ *= kMore;
            if (limit_ >= kFull) limit_ = std::numeric_limits<double>::infinity();
        }
    }
    if (!behind && !muchWaits) {
        last_.reset();
        quiet_ = 0;
        if (!emptySince_) emptySince_ = seconds;
        if (seconds - *emptySince_ >= kForget) Forget();
        return;
    }
    emptySince_.reset();
    skipped_ = skipped_ || behind;
    const auto before = std::exchange(last_, Seen{ seconds, delivered });
    if (!before) return;
    quiet_ += seconds - before->seconds;
    if (delivered <= before->delivered) return;
    if (quiet_ < kStandstill) {
        busySeconds_ += quiet_;
        busyBytes_ += double(delivered - before->delivered);
    }
    quiet_ = 0;
    if (busySeconds_ < kEnough) return;
    if (!skipped_) {
        // Full, but it keeps up. Only the newest second is kept, for when it does not.
        if (busySeconds_ > 1) busySeconds_ /= 2, busyBytes_ /= 2;
        return;
    }
    limit_ = std::min(limit_, std::max(kLeast, busyBytes_ * 8 / busySeconds_ * kShare));
    Forget();
}

void BitRate::Forget()
{
    busySeconds_ = busyBytes_ = 0;
    skipped_ = false;
}

void BitRate::HalveFrom(uint32_t bits) { limit_ = std::max(kLeast, bits / 2.0); }

void BitRate::ConnectAgain()
{
    last_.reset();
    Forget();
    quiet_ = 0;
    calmSince_.reset();
    emptySince_.reset();
    rising_ = false;
}

}
