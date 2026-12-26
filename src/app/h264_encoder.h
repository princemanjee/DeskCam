// Turns NV12 pictures into the H.264 of docs/protocol.md, section 7, with Media Foundation: with the
// encoder of the GPU when there is one that keeps to the rules, or else with the one that is part of Windows.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

#include "core/coarseness.h"
#include "core/feed_protocol.h"
#include "core/geometry.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct ICodecAPI;

namespace deskcam {

// For one size: one picture in, one frame out, no B pictures. Needs MFStartup and COM.
// It is told how coarse each picture is (core/coarseness.h), and keeps to the bit rate that way. An encoder of a GPU
// that does not do as it is told is not used. If the one of Windows does not, it keeps to the bit rate by itself, as
// all of them did before: then a frame can be as large as it likes.
class H264Encoder {
public:
    // Any: the GPU first. SoftwareAsBefore: the one of Windows, which keeps to the bit rate by itself.
    enum class Kind { Any, Software, SoftwareAsBefore };
    H264Encoder(Size size, uint32_t bitRate, Kind kind = Kind::Any);
    ~H264Encoder();
    H264Encoder(const H264Encoder&) = delete;

    // The data has been through the receiver's checks. `key`: a key frame is wanted; afterwards, whether it is
    // one. Throws when the encoder gives none, breaks a rule, or gives no key frame when one was wanted.
    // `most`: bytes that the frame may have. A picture that needs more is encoded again, coarser, and then its frame
    // is a key frame that nobody asked for. Only the coarsest picture there is may still be larger, and any frame
    // of an encoder that does not say how coarse its pictures are.
    // `coarsest`: too much waits on the link, and this picture is to cost as little as it can.
    // `same`: it is the picture before, once more. Only such a one gets as fine as the encoder can make it.
    Bytes Encode(const std::vector<uint8_t>& nv12, uint64_t microseconds, bool& key, size_t most = SIZE_MAX, bool coarsest = false, bool same = false);

    // May change at any time. The next frame may then be a key frame.
    void SetBitRate(uint32_t bits);
    uint32_t BitRate() const { return bitRate_; }
    Size PictureSize() const { return size_; }
    bool OnGpu() const { return onGpu_; }
    const std::wstring& Name() const { return name_; }
    // It is told how coarse each picture is, so no frame is larger than it may be.
    bool SaysHowCoarse() const { return how_.has_value(); }
    // After pictures that were skipped, its frame costs what a whole new picture does: core/coarseness.h.
    bool SkippingGainsNothing() const { return how_ && how_->SkippingGainsNothing(); }
    // The same picture once more would not look better.
    bool IsAsFineAsItGets() const { return !how_ || how_->IsAsFineAsItGets(); }

private:
    struct Events;

    void Open(winrt::com_ptr<IMFTransform> transform, bool saysHowCoarse);
    void OpenSoftware(bool saysHowCoarse);
    void Shutdown() noexcept;
    void Try();
    void Tell(int step);
    Bytes Once(const std::vector<uint8_t>& nv12, uint64_t microseconds, bool& key);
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
    int64_t lastAt_ = -1;                  // The encoder's time of the picture before.
    bool searchesNear_ = false;            // The encoder of Windows: see OpenSoftware.
    std::optional<Coarseness> how_;        // Not of an encoder that keeps to the bit rate by itself.
    int told_ = -1;                        // How coarse, as the encoder was told last.
};

}
