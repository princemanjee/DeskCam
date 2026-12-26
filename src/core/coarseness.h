// How coarse each picture is, which is the quantiser of H.264: from 0 to 51. An encoder would keep to a bit rate by
// itself, but then a picture in which everything is new is as large as most of a second of the bit rate, and nothing
// can be done about it. So the sender says it for each picture, and no frame is larger than the link carries in a
// fifth of a second.
// The same rules as Coarseness.swift on the Mac, and as the encoder on Linux has inside it (linux/src/h264.cpp). The
// sender for Windows uses this file.
#pragma once
#include <cstddef>
#include <cstdint>

namespace deskcam {

class Coarseness {
public:
    // A whole new picture of small text at 1920x1080 is about 1 MB at the finest of these, and each step is a tenth
    // less. The encoders of Windows need the coarsest step that H.264 has for such a picture to fit in a frame of
    // 100 KB: at 46, where Linux and the Mac stop, it is 140 to 190 KB.
    static constexpr int kFinest = 13, kCoarsest = 51, kFirst = 34;

    // skippingGainsNothing: what is known of the encoder before it has made a frame; see SkippingGainsNothing().
    // finestStill: the finest step of a picture that stands still. Finer than kFinest where the encoder's picture at
    // kFinest is not yet what was drawn.
    explicit Coarseness(uint32_t bitRate, bool skippingGainsNothing = false, int finestStill = kFinest)
        : bitRate_(bitRate), finestStill_(finestStill), gainsNothing_(skippingGainsNothing) {}

    // Bits a second. May change at any time.
    void SetBitRate(uint32_t bits) { bitRate_ = bits; }
    // For the next picture.
    int Step() const { return step_; }
    // Nothing is gained by sending a picture that stands still once more: its last frame was at the finest step, or
    // the next step would be a frame larger than one may be on this link.
    bool IsAsFineAsItGets() const;
    // After pictures that were skipped, the last frame cost what a whole new picture does: the encoder did not find
    // again what had moved. Then skipping makes the next frame large, and that one makes pictures wait again.
    bool SkippingGainsNothing() const { return gainsNothing_; }

    // Call before a picture is encoded; Step() is then for it. most: bytes that its frame may have. coarsest: too
    // much waits on the link, and this picture is as coarse as it gets. same: it is the picture before, once more.
    void Next(uint64_t microseconds, size_t most, bool coarsest = false, bool same = false);
    // The frame is larger than it may be. True: the same picture is to be encoded again, as a key frame, at what
    // Step() is now. tries: how often this picture was encoded again already.
    bool Again(size_t size, bool isKey, size_t most, int tries);
    // Call with the frame that goes out. It was made at Step(), which is for the next picture after this.
    void Made(size_t size, bool isKey);

private:
    double Whole(int step) const;
    double Room(bool still) const;

    uint32_t bitRate_;
    const int finestStill_;
    int step_ = kFirst;
    double owed_ = 0;        // Bytes that the frames are ahead of the bit rate.
    uint64_t last_ = 0;      // The time of the frame before.
    double passed_ = 0;      // Seconds from the frame before to this one.
    size_t most_ = SIZE_MAX; // Bytes that a frame may have, as last said.
    int finer_ = 0;          // By so many steps this picture is finer than the one before.
    double whole_ = 0;       // Bytes of a picture in which everything is new,
    int wholeAt_ = 0;        // at this step.
    double keyFrame_ = 0;    // Bytes of the last key frame,
    int keyFrameAt_ = 0;     // at this step. Not forgotten.
    int skipped_ = 0;        // Pictures that were skipped before this one.
    bool same_ = false;      // This picture is the one before, once more.
    bool gainsNothing_;
};

}
