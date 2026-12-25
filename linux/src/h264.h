// H.264 with OpenH264.
#pragma once
#include "core/geometry.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

class ISVCDecoder;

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

}
