#include "h264.h"

#include "core/feed_protocol.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <wels/codec_api.h>

namespace deskcam {

void H264Decoder::End::operator()(ISVCDecoder* decoder) const
{
    decoder->Uninitialize();
    WelsDestroyDecoder(decoder);
}

H264Decoder::H264Decoder(Size size) : size_(size)
{
    ISVCDecoder* made = nullptr;
    if (WelsCreateDecoder(&made) || !made) throw std::runtime_error("no H.264 decoder");
    decoder_.reset(made);
    int quiet = WELS_LOG_QUIET;
    made->SetOption(DECODER_OPTION_TRACE_LEVEL, &quiet);
    SDecodingParam how{};
    how.uiTargetDqLayer = 0xFF;
    how.eEcActiveIdc = ERROR_CON_DISABLE; // A broken picture is an error, and never filled in.
    how.sVideoProperty.size = sizeof(how.sVideoProperty);
    how.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
    if (made->Initialize(&how)) throw std::runtime_error("the H.264 decoder does not start");
}

bool H264Decoder::Decode(std::span<const uint8_t> frame, std::vector<uint8_t>& i420)
{
    uint8_t* planes[3]{};
    SBufferInfo info{};
    const auto check = [](int state) {
        if (state & ~dsFramePending) throw std::runtime_error("the frame cannot be decoded");
    };
    check(decoder_->DecodeFrameNoDelay(frame.data(), int(frame.size()), planes, &info));
    // It keeps every picture of a Main or High stream until the next one comes, in case that is to be shown first. In
    // this protocol it never is.
    if (info.iBufferStatus != 1) {
        info = {};
        check(decoder_->FlushFrame(planes, &info));
    }
    if (info.iBufferStatus != 1) return false;

    // Never trust that the decoder gives what the stream promised.
    const auto& made = info.UsrData.sSystemBuffer;
    const int width = int(size_.width), height = int(size_.height);
    if (made.iWidth != width || made.iHeight != height || made.iFormat != videoFormatI420 || made.iStride[0] < width
        || made.iStride[1] < width / 2 || !planes[0] || !planes[1] || !planes[2])
        throw std::runtime_error("the picture has another size");
    i420.resize(size_t(width) * height * 3 / 2);
    uint8_t* to = i420.data();
    for (int plane = 0; plane < 3; ++plane) {
        const int part = plane ? 2 : 1, stride = made.iStride[plane ? 1 : 0];
        for (int row = 0; row < height / part; ++row, to += width / part)
            std::memcpy(to, planes[plane] + ptrdiff_t(stride) * row, size_t(width / part));
    }
    return true;
}

// Encoder

void H264Encoder::End::operator()(ISVCEncoder* encoder) const
{
    encoder->Uninitialize();
    WelsDestroySVCEncoder(encoder);
}

namespace {
// The quantiser, which is how coarse a picture is: from 0 to 51 in H.264. A whole new picture of small text at
// 1920x1080 is about 1 MB at the finest of these and 60 KB at the coarsest, and each step is a tenth less. Above the
// coarsest, moving text costs more again and can hardly be read.
constexpr int kFinest = 13, kCoarsest = 46, kFirst = 34;
constexpr double kSmallerByStep = 0.9;
constexpr double kAhead = 0.25; // Seconds of the bit rate that frames may be ahead of it.
constexpr double kAfterSkipped = 0.6; // Of the largest frame there may be.
constexpr double kForgetting = 0.98;  // Of what is known, with every frame.
constexpr double kWorthIt = 0.8;      // Of a frame: what it may cost at most when it is made again.
constexpr double kStill = 1.5;        // Of the largest frame: what one may be that makes a still picture finer.
}

// OpenH264 would keep to a bit rate by itself, but it changes how coarse it is by a few steps a frame at most. A
// picture in which everything is new then is as large as a second of the bit rate, and nothing can be done about it.
// So its rate control is off, and this class says how coarse each picture is.
H264Encoder::H264Encoder(Size size, uint32_t bitRate) : size_(size), bitRate_(bitRate), step_(kFirst)
{
    ISVCEncoder* made = nullptr;
    if (WelsCreateSVCEncoder(&made) || !made) throw std::runtime_error("no H.264 encoder");
    encoder_.reset(made);
    int quiet = WELS_LOG_QUIET;
    made->SetOption(ENCODER_OPTION_TRACE_LEVEL, &quiet);
    SEncParamExt how{};
    made->GetDefaultParams(&how);
    how.iUsageType = CAMERA_VIDEO_REAL_TIME;
    how.iPicWidth = int(size.width), how.iPicHeight = int(size.height);
    how.iTargetBitrate = int(bitRate);
    how.iRCMode = RC_OFF_MODE;
    how.iMinQp = kFinest - 6, how.iMaxQp = 51; // For the parts of a picture, which it makes finer or coarser than the whole.
    how.fMaxFrameRate = 30;
    how.uiIntraPeriod = 0; // Key frames only when they are asked for,
    how.bEnableSceneChangeDetect = false; // and none of its own.
    how.eSpsPpsIdStrategy = CONSTANT_ID;
    how.bEnableFrameSkip = false; // Pictures are skipped before they come here.
    how.bEnableLongTermReference = false; // The protocol forbids it.
    how.bEnableBackgroundDetection = false; // With it, a still picture stays as coarse as it was at first.
    how.iMultipleThreadIdc = 1;
    auto& layer = how.sSpatialLayers[0];
    layer.iVideoWidth = how.iPicWidth, layer.iVideoHeight = how.iPicHeight;
    layer.fFrameRate = 30;
    layer.iSpatialBitrate = how.iTargetBitrate;
    layer.iDLayerQp = step_;
    layer.uiProfileIdc = PRO_BASELINE; // It cannot have B pictures, so no decoder holds a picture back to wait for one.
    layer.sSliceArgument.uiSliceMode = SM_SINGLE_SLICE;
    layer.bVideoSignalTypePresent = layer.bColorDescriptionPresent = true;
    layer.uiVideoFormat = VF_UNDEF;
    layer.bFullRange = false;
    layer.uiColorPrimaries = CP_BT709, layer.uiTransferCharacteristics = TRC_BT709, layer.uiColorMatrix = CM_BT709;
    if (made->InitializeExt(&how)) throw std::runtime_error("the H.264 encoder does not start");
    used_ = step_;
}

void H264Encoder::SetBitRate(uint32_t bits) { bitRate_ = bits; }

// At the finest step, or the next step would be a frame larger than one may be on this link.
bool H264Encoder::IsAsFineAsItGets() const { return step_ <= kFinest || (whole_ > 0 && Whole(step_ - 1) / 10 > Room(true)); }

// Bytes that a frame may have which makes the picture finer. Nobody waits for the next picture of one that stands
// still, so there it may be half as large again as other frames, which is what the link carries in 0.3 seconds: a
// page of small text would never get fine otherwise. A change that comes right behind it is still not half a second late.
double H264Encoder::Room(bool still) const
{
    return still ? double(most_) * kStill : std::min(bitRate_ / 8.0 * kAhead / 4, double(most_) * kAfterSkipped);
}

// What a picture in which everything is new would cost at this step. 0: not known.
double H264Encoder::Whole(int step) const { return whole_ * std::pow(kSmallerByStep, step - wholeAt_); }

std::vector<uint8_t> H264Encoder::Encode(const std::vector<uint8_t>& i420, uint64_t microseconds, bool& key, size_t most)
{
    most_ = most;
    const double passed = last_ && microseconds > last_ ? std::min(double(microseconds - last_) / 1e6, 1.0) : 0;
    last_ = microseconds;
    // After pictures that were skipped so much has moved that the encoder finds little of it again, and the frame
    // costs nearly what a new picture does. One like that would be the next to make pictures wait.
    if (const int skipped = int(passed * 30 + 0.5) - 1; skipped > 0) {
        finer_ = 0;
        if (skipped == 1 || !whole_) step_ += 2 * std::min(skipped, 4);
        else
            while (step_ < kCoarsest && Whole(step_) > double(most) * kAfterSkipped) ++step_;
        step_ = std::min(step_, kCoarsest);
    }
    std::vector<uint8_t> frame = Once(i420, microseconds, key);
    // Too large: the same picture again, coarser. The first try was never sent, but the encoder builds on it, so only
    // a key frame is right now. That costs what a whole new picture does. Most frames that are too large are one, but
    // not all: when the link has just fallen behind, a frame of the usual size is too large. As a key frame it would
    // be larger still, so it goes as it is.
    for (int tries = 0; frame.size() > most && step_ < kCoarsest && tries < 3; ++tries) {
        // A frame that is finer than the one before costs more than was thought now and then. Made again it would be
        // a key frame and coarse, and the same would come again. It goes as it is, unless it is far too large.
        if (finer_ > 0 && frame.size() / 2 <= most) break;
        // So many steps make a frame smaller by so many times.
        const auto steps = [](double times) { return int(std::ceil(std::log(times) / -std::log(kSmallerByStep))); };
        int coarser = step_ + steps(double(frame.size()) / double(most)) + 2;
        if (!key && keyFrame_ > 0) {
            // What a key frame costs is known from the last one, and so is the step at which one is small enough.
            coarser = std::clamp(keyFrameAt_ + steps(keyFrame_ / (double(most) * kWorthIt)), step_ + 1, kCoarsest);
            if (keyFrame_ * std::pow(kSmallerByStep, coarser - keyFrameAt_) > double(frame.size()) * kWorthIt) break;
        }
        step_ = std::min(kCoarsest, coarser);
        key = true;
        finer_ = 0;
        frame = Once(i420, microseconds, key);
    }
    const double size = double(frame.size());

    // What is known of a whole new picture: a key frame is one, a frame after a finer step is the tenth of one for
    // each step, and no frame is more than one. It is forgotten bit by bit, because the picture may be another by now,
    // but not while nothing moves: it is the same picture then, and forgetting what it costs would make a step finer
    // look cheap, its frame too large, and the picture coarse again as a key frame, for ever.
    if (size >= bitRate_ / 8.0 / 30 / 4) whole_ *= kForgetting;
    if (key) whole_ = keyFrame_ = size, wholeAt_ = keyFrameAt_ = used_;
    else if (finer_) whole_ = size * 10 / finer_, wholeAt_ = used_;
    else if (size > Whole(used_)) whole_ = size, wholeAt_ = used_;

    // How coarse the next one is. Frames may be ahead of the bit rate for a while, so one large frame changes
    // nothing; frames that are too large one after the other make it coarser, unless one is large because it is finer
    // than the one before, or a picture that stands still would get finer and coarser for ever; and it gets finer
    // when all is paid and the frame that this takes is not a large one itself.
    const double second = bitRate_ / 8.0, ahead = second * kAhead, each = second / 30;
    owed_ = std::max(0.0, owed_ - second * passed) + size;
    const bool wasFiner = std::exchange(finer_, 0) > 0;
    if (owed_ > ahead && size > each && !wasFiner) step_ += owed_ > 2 * ahead ? 2 : 1;
    else if (owed_ < ahead / 4) {
        // Nearly nothing moves: nobody waits for the next picture, so the frame may be larger and it goes faster.
        const bool still = size < each / 4;
        for (const int steps : { still ? 3 : 1, 1 }) {
            if (step_ - steps < kFinest || Whole(step_ - steps) * steps / 10 > Room(still)) continue;
            finer_ = steps;
            break;
        }
        step_ -= finer_;
    }
    step_ = std::clamp(step_, kFinest, kCoarsest);
    return frame;
}

std::vector<uint8_t> H264Encoder::Once(const std::vector<uint8_t>& i420, uint64_t microseconds, bool& key)
{
    const int width = int(size_.width), height = int(size_.height);
    if (i420.size() != size_t(width) * height * 3 / 2) throw std::runtime_error("the picture has another size");
    if (used_ != step_) {
        SEncParamExt how{};
        if (encoder_->GetOption(ENCODER_OPTION_SVC_ENCODE_PARAM_EXT, &how)) throw std::runtime_error("the encoder does not say how it is set");
        how.sSpatialLayers[0].iDLayerQp = step_;
        if (encoder_->SetOption(ENCODER_OPTION_SVC_ENCODE_PARAM_EXT, &how)) throw std::runtime_error("the encoder cannot be set");
        used_ = step_;
    }
    if (key && encoder_->ForceIntraFrame(true)) throw std::runtime_error("the encoder gives no key frame");

    SSourcePicture picture{};
    picture.iColorFormat = videoFormatI420;
    picture.iPicWidth = width, picture.iPicHeight = height;
    picture.iStride[0] = width, picture.iStride[1] = picture.iStride[2] = width / 2;
    picture.pData[0] = const_cast<uint8_t*>(i420.data()); // It only reads.
    picture.pData[1] = picture.pData[0] + ptrdiff_t(width) * height;
    picture.pData[2] = picture.pData[1] + ptrdiff_t(width) * height / 4;
    picture.uiTimeStamp = static_cast<long long>(microseconds / 1000);
    SFrameBSInfo made{};
    if (encoder_->EncodeFrame(&picture, &made)) throw std::runtime_error("the picture cannot be encoded");

    std::vector<uint8_t> frame;
    for (int i = 0; i < made.iLayerNum; ++i) {
        const auto& layer = made.sLayerInfo[i];
        size_t length = 0;
        for (int n = 0; n < layer.iNalCount; ++n) length += size_t(layer.pNalLengthInByte[n]);
        frame.insert(frame.end(), layer.pBsBuf, layer.pBsBuf + length);
    }
    const bool isKey = made.eFrameType == videoFrameTypeIDR;
    if (key && !isKey) throw std::runtime_error("the encoder gives no key frame");
    key = isKey;
    CheckPicture(frame, key, size_); // Nothing goes out that the other side would refuse.
    return frame;
}

}

