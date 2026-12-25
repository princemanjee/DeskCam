#include "h264.h"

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

}
