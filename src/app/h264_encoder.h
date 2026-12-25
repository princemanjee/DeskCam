// Turns NV12 pictures into the H.264 of docs/protocol.md, section 7, with Media Foundation: with the
// encoder of the GPU when there is one that keeps to the rules, or else with the one that is part of Windows.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

#include "core/feed_protocol.h"
#include "core/geometry.h"

#include <cstdint>
#include <string>
#include <vector>

struct ICodecAPI;

namespace deskcam {

// For one size: one picture in, one frame out, no B pictures. Needs MFStartup and COM.
class H264Encoder {
public:
    enum class Kind { Any, Software }; // Any: the GPU first.
    H264Encoder(Size size, uint32_t bitRate, Kind kind = Kind::Any);
    ~H264Encoder();
    H264Encoder(const H264Encoder&) = delete;

    // The data has been through the receiver's checks. `key`: a key frame is wanted; afterwards, whether it is
    // one. Throws when the encoder gives none, breaks a rule, or gives no key frame when one was wanted.
    Bytes Encode(const std::vector<uint8_t>& nv12, uint64_t microseconds, bool& key);

    // May change at any time. The next frame may then be a key frame.
    void SetBitRate(uint32_t bits);
    uint32_t BitRate() const { return bitRate_; }
    Size PictureSize() const { return size_; }
    bool OnGpu() const { return onGpu_; }
    const std::wstring& Name() const { return name_; }

private:
    struct Events;

    void Open(winrt::com_ptr<IMFTransform> transform);
    void OpenSoftware();
    void Shutdown() noexcept;
    void Try();
    Bytes Take(bool& key);
    Bytes Tidy(const Bytes& data, bool key);
    winrt::com_ptr<IMFMediaType> Type(const GUID& subtype) const;

    const Size size_;
    uint32_t bitRate_;
    bool onGpu_ = false;
    std::wstring name_;
    winrt::com_ptr<IMFTransform> transform_;
    winrt::com_ptr<ICodecAPI> codec_;
    winrt::com_ptr<Events> events_; // Only of an encoder that works on its own time, as those of GPUs do.
    Bytes parameters_;              // SPS and PPS of the last key frame that had them.
    int64_t firstTime_ = -1, startAt_ = 0; // Of the first picture: the caller's time, and the encoder's.
};

}
