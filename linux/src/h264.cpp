#include "h264.h"

#include "core/feed_protocol.h"

#include <cstring>
#include <stdexcept>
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

H264Encoder::H264Encoder(Size size, uint32_t bitRate) : size_(size), bitRate_(bitRate)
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
    how.iRCMode = RC_BITRATE_MODE;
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
    layer.uiProfileIdc = PRO_BASELINE; // It cannot have B pictures, so no decoder holds a picture back to wait for one.
    layer.sSliceArgument.uiSliceMode = SM_SINGLE_SLICE;
    layer.bVideoSignalTypePresent = layer.bColorDescriptionPresent = true;
    layer.uiVideoFormat = VF_UNDEF;
    layer.bFullRange = false;
    layer.uiColorPrimaries = CP_BT709, layer.uiTransferCharacteristics = TRC_BT709, layer.uiColorMatrix = CM_BT709;
    if (made->InitializeExt(&how)) throw std::runtime_error("the H.264 encoder does not start");
}

void H264Encoder::SetBitRate(uint32_t bits)
{
    if (bits == bitRate_) return;
    SBitrateInfo rate{};
    rate.iLayer = SPATIAL_LAYER_ALL;
    rate.iBitrate = int(bits);
    if (!encoder_->SetOption(ENCODER_OPTION_BITRATE, &rate)) bitRate_ = bits;
}

std::vector<uint8_t> H264Encoder::Encode(const std::vector<uint8_t>& i420, uint64_t microseconds, bool& key)
{
    const int width = int(size_.width), height = int(size_.height);
    if (i420.size() != size_t(width) * height * 3 / 2) throw std::runtime_error("the picture has another size");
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
