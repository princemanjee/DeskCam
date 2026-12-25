// H.264 with OpenH264, both ways: docs/protocol.md, section 7.
#pragma once
#include "core/geometry.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

class ISVCDecoder;
class ISVCEncoder;

namespace deskcam {

// For one size. The first frame must be a key frame, and each one must have passed CheckPicture.
class H264Decoder {
public:
    explicit H264Decoder(Size size);

    // One frame in, and its picture out at once: tightly packed I420. False when the decoder gave none.
    // Throws when the frame cannot be decoded or gives another size.
    bool Decode(std::span<const uint8_t> frame, std::vector<uint8_t>& i420);

private:
    struct End {
        void operator()(ISVCDecoder* decoder) const;
    };

    const Size size_;
    std::unique_ptr<ISVCDecoder, End> decoder_;
};

// For one size: one picture in, one frame out.
class H264Encoder {
public:
    // Throws when it does not start.
    H264Encoder(Size size, uint32_t bitRate);

    // `i420` is tightly packed. The frame has been through CheckPicture. `key`: a key frame is wanted; afterwards,
    // whether it is one. Throws when the picture cannot be encoded or the frame breaks a rule.
    // `most`: bytes that the frame may have. A picture that needs more is encoded again, coarser, and then its frame
    // is a key frame that nobody asked for. Only the coarsest picture there is may still be larger.
    std::vector<uint8_t> Encode(const std::vector<uint8_t>& i420, uint64_t microseconds, bool& key, size_t most = SIZE_MAX);

    // From the next frame on. Over a few seconds the frames have this many bits a second, or fewer when the pictures
    // are as fine as they get.
    void SetBitRate(uint32_t bits);
    uint32_t BitRate() const { return bitRate_; }
    Size PictureSize() const { return size_; }
    // The same picture once more would not look better.
    bool IsAsFineAsItGets() const;

private:
    struct End {
        void operator()(ISVCEncoder* encoder) const;
    };
    std::vector<uint8_t> Once(const std::vector<uint8_t>& i420, uint64_t microseconds, bool& key);
    double Whole(int step) const;
    double Room(bool still) const;

    const Size size_;
    uint32_t bitRate_;
    int step_;            // How coarse the next picture is.
    int used_ = 0;        // What the encoder was told last.
    double owed_ = 0;     // Bytes that the frames are ahead of the bit rate.
    uint64_t last_ = 0;   // The time of the frame before.
    size_t most_ = SIZE_MAX; // Bytes that a frame may have, as last said.
    int finer_ = 0;       // By so many steps the next picture is finer than the one before.
    double whole_ = 0;    // Bytes of a picture in which everything is new,
    int wholeAt_ = 0;     // at this step.
    double keyFrame_ = 0; // Bytes of the last key frame,
    int keyFrameAt_ = 0;  // at this step. Not forgotten.
    std::unique_ptr<ISVCEncoder, End> encoder_;
};

}
