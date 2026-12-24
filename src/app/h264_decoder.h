// Turns H.264 frames into NV12 with the decoder that is part of Windows.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

#include "core/geometry.h"

#include <cstdint>
#include <span>
#include <vector>

namespace deskcam {

// For one size. The first frame must be a key frame. Needs MFStartup and COM.
class H264Decoder {
public:
    explicit H264Decoder(Size size);

    // One frame in, and with a low delay stream one picture out, tightly packed. False when the
    // decoder gave none yet. Throws when the frame cannot be decoded or gives another size.
    bool Decode(std::span<const uint8_t> frame, uint64_t microseconds, std::vector<uint8_t>& nv12);

    // After a Decode that gave none: the newest picture, if one is ready by now.
    bool TakeLate(std::vector<uint8_t>& nv12);

private:
    void ChooseOutput();
    bool TakeOutput(std::vector<uint8_t>& nv12);
    void Copy(IMFSample* sample, std::vector<uint8_t>& nv12) const;

    const Size size_;
    winrt::com_ptr<IMFTransform> transform_;
    // Of the pictures the decoder gives: the memory they take, and which part is the picture.
    Size coded_;
    uint32_t stride_ = 0, left_ = 0, top_ = 0;
};

}
