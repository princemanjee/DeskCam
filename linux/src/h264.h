// H.264 with OpenH264, both ways: docs/protocol.md, section 7.
#pragma once
#include "core/geometry.h"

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
    std::vector<uint8_t> Encode(const std::vector<uint8_t>& i420, uint64_t microseconds, bool& key);

    // From the next frame on.
    void SetBitRate(uint32_t bits);
    uint32_t BitRate() const { return bitRate_; }
    Size PictureSize() const { return size_; }

private:
    struct End {
        void operator()(ISVCEncoder* encoder) const;
    };

    const Size size_;
    uint32_t bitRate_;
    std::unique_ptr<ISVCEncoder, End> encoder_;
};

}
