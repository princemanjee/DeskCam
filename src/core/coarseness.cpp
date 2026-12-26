#include "core/coarseness.h"

#include <algorithm>
#include <cmath>

namespace deskcam {

namespace {
constexpr double kSmallerByStep = 0.9;
constexpr double kAhead = 0.25;       // Seconds of the bit rate that frames may be ahead of it.
constexpr double kAfterSkipped = 0.6; // Of the largest frame there may be.
constexpr double kForgetting = 0.98;  // Of what is known, with every frame.
constexpr double kWorthIt = 0.8;      // Of a frame: what it may cost at most when it is made again.
constexpr double kStill = 1.5;        // Of the largest frame: what one may be that makes a still picture finer.
constexpr double kNotFound = 0.6;     // Of a whole picture: a frame after skipped pictures that costs more found nothing again,
constexpr double kFound = 0.3;        // and one that costs less found it.

// So many steps make a frame smaller by so many times.
int Steps(double times) { return int(std::ceil(std::log(times) / -std::log(kSmallerByStep))); }
}

// Not while the next picture is finer than the last: that frame is still to be made.
bool Coarseness::IsAsFineAsItGets() const
{
    return finer_ == 0 && (step_ <= finestStill_ || (whole_ > 0 && Whole(step_ - 1) / 10 > Room(true)));
}

// Bytes that a frame may have which makes the picture finer. Nobody waits for the next picture of one that stands
// still, so there it may be half as large again as other frames, which is what the link carries in 0.3 seconds: a
// page of small text would never get fine otherwise. A change that comes right behind it is still not half a second
// late.
double Coarseness::Room(bool still) const
{
    return still ? double(most_) * kStill : std::min(bitRate_ / 8.0 * kAhead / 4, double(most_) * kAfterSkipped);
}

// What a picture in which everything is new would cost at this step. 0: not known.
double Coarseness::Whole(int step) const { return whole_ * std::pow(kSmallerByStep, step - wholeAt_); }

void Coarseness::Next(uint64_t microseconds, size_t most, bool coarsest, bool same)
{
    most_ = most, same_ = same;
    if (coarsest) step_ = kCoarsest, finer_ = 0;
    passed_ = last_ && microseconds > last_ ? std::min(double(microseconds - last_) / 1e6, 1.0) : 0;
    last_ = microseconds;
    // After pictures that were skipped so much has moved that the encoder finds little of it again, and the frame
    // costs nearly what a new picture does. One like that would be the next to make pictures wait.
    const int skipped = int(passed_ * 30 + 0.5) - 1;
    skipped_ = std::max(skipped, 0);
    if (skipped <= 0) return;
    finer_ = 0;
    if (skipped == 1 || !whole_) step_ += 2 * std::min(skipped, 4);
    else
        while (step_ < kCoarsest && Whole(step_) > double(most) * kAfterSkipped) ++step_;
    step_ = std::min(step_, kCoarsest);
}

// The first try is never sent, but the encoder builds on it, so only a key frame is right then. That costs what a
// whole new picture does. Most frames that are too large are one, but not all: when the link has just fallen behind,
// a frame of the usual size is too large. As a key frame it would be larger still, so it goes as it is.
bool Coarseness::Again(size_t size, bool isKey, size_t most, int tries)
{
    if (size <= most || step_ >= kCoarsest || tries >= 3) return false;
    // A frame that is finer than the one before costs more than was thought now and then. Made again it would be a
    // key frame and coarse, and the same would come again. It goes as it is, unless it is far too large.
    if (finer_ > 0 && size / 2 <= most) return false;
    const double room = double(std::max<size_t>(most, 1));
    int coarser = step_ + Steps(double(size) / room) + 2;
    if (!isKey && keyFrame_ > 0) {
        // What a key frame costs is known from the last one, and so is the step at which one is small enough.
        coarser = std::min(std::max(keyFrameAt_ + Steps(keyFrame_ / (room * kWorthIt)), step_ + 1), kCoarsest);
        if (keyFrame_ * std::pow(kSmallerByStep, coarser - keyFrameAt_) > double(size) * kWorthIt) return false;
    }
    step_ = std::min(kCoarsest, coarser);
    finer_ = 0;
    return true;
}

void Coarseness::Made(size_t bytes, bool isKey)
{
    const double size = double(bytes);
    const int used = step_;
    // Whether the encoder found again what moved while pictures were skipped. A key frame says nothing about that,
    // and after one picture little has moved.
    if (!isKey && skipped_ >= 2 && keyFrame_ > 0) {
        const double whole = keyFrame_ * std::pow(kSmallerByStep, used - keyFrameAt_);
        if (size > whole * kNotFound) gainsNothing_ = true;
        else if (size < whole * kFound) gainsNothing_ = false;
    }
    skipped_ = 0;
    // What is known of a whole new picture: a key frame is one, a frame after a finer step is the tenth of one for
    // each step, and no frame is more than one. It is forgotten bit by bit, because the picture may be another by now,
    // but not while nothing moves: it is the same picture then, and forgetting what it costs would make a step finer
    // look cheap, its frame too large, and the picture coarse again as a key frame, for ever.
    if (size >= bitRate_ / 8.0 / 30 / 4) whole_ *= kForgetting;
    if (isKey) whole_ = keyFrame_ = size, wholeAt_ = keyFrameAt_ = used;
    else if (finer_ > 0) whole_ = size * 10 / finer_, wholeAt_ = used;
    else if (size > Whole(used)) whole_ = size, wholeAt_ = used;

    // How coarse the next one is. Frames may be ahead of the bit rate for a while, so one large frame changes
    // nothing; frames that are too large one after the other make it coarser, unless one is large because it is finer
    // than the one before, or a picture that stands still would get finer and coarser for ever; and it gets finer
    // when all is paid and the frame that this takes is not a large one itself.
    const double second = bitRate_ / 8.0, ahead = second * kAhead, each = second / 30;
    owed_ = std::max(0.0, owed_ - second * passed_) + size;
    const bool wasFiner = finer_ > 0;
    finer_ = 0;
    // Only a picture that is the same once more gets finer than a moving one may be.
    const int finest = same_ ? std::min(finestStill_, kFinest) : kFinest;
    if (owed_ > ahead && size > each && !wasFiner) step_ += owed_ > 2 * ahead ? 2 : 1;
    else if (owed_ < ahead / 4) {
        // Nobody waits for the next picture of one that stands still, so the frame may be larger and it goes faster.
        // Below the finest step of a moving picture it is one step at a time: three do not cost three times as much
        // there, so what a whole picture costs would be taken for less than it is.
        const bool small = size < each / 4;
        for (const int steps : { small && step_ - 3 >= kFinest ? 3 : 1, 1 }) {
            if (step_ - steps < finest || Whole(step_ - steps) * steps / 10 > Room(small || same_)) continue;
            finer_ = steps;
            break;
        }
        step_ -= finer_;
    }
    step_ = std::clamp(step_, finest, kCoarsest);
}

}
