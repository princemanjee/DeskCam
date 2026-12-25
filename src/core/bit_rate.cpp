#include "core/bit_rate.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace deskcam {

namespace {
constexpr double kFull = 10'000'000;
constexpr double kLeast = 250'000;
constexpr double kShare = 0.6;      // Of the link.
constexpr double kEnough = 0.3;     // Seconds of falling behind before it counts.
constexpr double kCalm = 3;         // Seconds of keeping up before it gets more.
constexpr double kStandstill = 0.5; // Seconds without a byte are a break and not a speed.
constexpr double kMostWaiting = 64 * 1024, kLeastWaiting = 8 * 1024;
}

uint32_t BitRate::Bits(uint32_t most) const { return uint32_t(std::min(double(most), limit_)); }

uint64_t BitRate::MayWait(double roundTrip) const
{
    const bool limited = std::isfinite(limit_);
    const double speed = (limited ? limit_ / kShare : kFull) / 8;
    return uint64_t((limited ? std::clamp(speed * 0.06, kLeastWaiting, kMostWaiting) : kMostWaiting) + speed * roundTrip);
}

void BitRate::Look(double seconds, uint64_t delivered, bool behind)
{
    if (!behind) {
        last_.reset();
        quiet_ = 0;
        if (!std::isfinite(limit_)) return;
        if (!calmSince_) calmSince_ = seconds;
        if (seconds - *calmSince_ < kCalm) return;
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

void BitRate::HalveFrom(uint32_t bits) { limit_ = std::max(kLeast, bits / 2.0); }

void BitRate::ConnectAgain()
{
    last_.reset();
    busySeconds_ = busyBytes_ = quiet_ = 0;
    calmSince_.reset();
}

}
