#include "app/h264_decoder.h"

#include <codecapi.h>
#include <mferror.h>
#include <wmcodecdsp.h>

#include <cstring>

using winrt::check_hresult;
using winrt::com_ptr;

namespace deskcam {

namespace {
constexpr int kMaxWaitMs = 10; // Well below the time between two frames.
}

H264Decoder::H264Decoder(Size size) : size_(size)
{
    transform_ = winrt::create_instance<IMFTransform>(CLSID_MSH264DecoderMFT, CLSCTX_INPROC_SERVER);
    com_ptr<IMFAttributes> options;
    check_hresult(transform_->GetAttributes(options.put()));
    check_hresult(options->SetUINT32(CODECAPI_AVLowLatencyMode, TRUE)); // Give each picture at once.

    com_ptr<IMFMediaType> input;
    check_hresult(MFCreateMediaType(input.put()));
    check_hresult(input->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check_hresult(input->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264));
    check_hresult(input->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    check_hresult(MFSetAttributeSize(input.get(), MF_MT_FRAME_SIZE, size.width, size.height));
    check_hresult(transform_->SetInputType(0, input.get(), 0));
    ChooseOutput();
    check_hresult(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
    check_hresult(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
}

void H264Decoder::ChooseOutput()
{
    for (DWORD i = 0;; ++i) {
        com_ptr<IMFMediaType> type;
        check_hresult(transform_->GetOutputAvailableType(0, i, type.put()));
        GUID subtype{};
        check_hresult(type->GetGUID(MF_MT_SUBTYPE, &subtype));
        if (subtype != MFVideoFormat_NV12) continue;
        check_hresult(transform_->SetOutputType(0, type.get(), 0));

        check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &coded_.width, &coded_.height));
        stride_ = MFGetAttributeUINT32(type.get(), MF_MT_DEFAULT_STRIDE, coded_.width);
        left_ = top_ = 0;
        MFVideoArea area{};
        if (SUCCEEDED(type->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof(area), nullptr))
            && area.OffsetX.value >= 0 && area.OffsetY.value >= 0) {
            left_ = uint32_t(area.OffsetX.value);
            top_ = uint32_t(area.OffsetY.value);
        }
        return;
    }
}

bool H264Decoder::Decode(std::span<const uint8_t> frame, uint64_t microseconds, std::vector<uint8_t>& nv12)
{
    com_ptr<IMFMediaBuffer> buffer;
    check_hresult(MFCreateMemoryBuffer(DWORD(frame.size()), buffer.put()));
    BYTE* to = nullptr;
    check_hresult(buffer->Lock(&to, nullptr, nullptr));
    memcpy(to, frame.data(), frame.size());
    check_hresult(buffer->Unlock());
    check_hresult(buffer->SetCurrentLength(DWORD(frame.size())));
    com_ptr<IMFSample> sample;
    check_hresult(MFCreateSample(sample.put()));
    check_hresult(sample->AddBuffer(buffer.get()));
    check_hresult(sample->SetSampleTime(LONGLONG(microseconds % (1ull << 58)) * 10)); // In 100 ns; must not overflow.

    // All output was taken after the frame before, so the decoder has room.
    check_hresult(transform_->ProcessInput(0, sample.get(), 0));
    // The decoder works on threads of its own and sometimes says "more input" a moment before the picture
    // is ready. Usually that is one millisecond; on a busy PC it can be more, and then TakeLate gets it.
    for (int ms = 0; ms < kMaxWaitMs; ++ms) {
        if (TakeLate(nv12)) return true;
        Sleep(1);
    }
    return TakeLate(nv12);
}

bool H264Decoder::TakeLate(std::vector<uint8_t>& nv12)
{
    bool any = false;
    while (TakeOutput(nv12)) any = true;
    return any;
}

bool H264Decoder::TakeOutput(std::vector<uint8_t>& nv12)
{
    for (int changes = 0;;) {
        MFT_OUTPUT_STREAM_INFO info{};
        check_hresult(transform_->GetOutputStreamInfo(0, &info));
        MFT_OUTPUT_DATA_BUFFER output{};
        com_ptr<IMFSample> sample;
        if (!(info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))) {
            com_ptr<IMFMediaBuffer> buffer;
            check_hresult(MFCreateSample(sample.put()));
            check_hresult(MFCreateMemoryBuffer(info.cbSize, buffer.put()));
            check_hresult(sample->AddBuffer(buffer.get()));
            output.pSample = sample.get();
        }
        DWORD status = 0;
        const HRESULT hr = transform_->ProcessOutput(0, 1, &output, &status);
        com_ptr<IMFCollection> events;
        events.attach(output.pEvents);
        if (!sample) sample.attach(output.pSample); // The decoder made it.

        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return false;
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE && ++changes < 4) {
            ChooseOutput();
            continue;
        }
        check_hresult(hr);
        Copy(sample.get(), nv12);
        return true;
    }
}

void H264Decoder::Copy(IMFSample* sample, std::vector<uint8_t>& nv12) const
{
    // Never trust that the decoder gives what the stream promised.
    if (coded_.width > 4096 || coded_.height > 4096 || left_ > coded_.width || top_ > coded_.height
        || coded_.width - left_ < size_.width || coded_.height - top_ < size_.height || stride_ < coded_.width || stride_ > 8192
        || left_ % 2 || top_ % 2)
        winrt::throw_hresult(MF_E_INVALIDMEDIATYPE);
    com_ptr<IMFMediaBuffer> buffer;
    check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
    BYTE* data = nullptr;
    DWORD length = 0;
    check_hresult(buffer->Lock(&data, nullptr, &length));
    const bool whole = length >= size_t(stride_) * coded_.height * 3 / 2;
    if (whole) {
        nv12.resize(Nv12Bytes(size_));
        uint8_t* out = nv12.data();
        const uint8_t* y = data + size_t(stride_) * top_ + left_;
        for (uint32_t row = 0; row < size_.height; ++row, out += size_.width) memcpy(out, y + size_t(stride_) * row, size_.width);
        const uint8_t* uv = data + size_t(stride_) * (coded_.height + top_ / 2) + left_;
        for (uint32_t row = 0; row < size_.height / 2; ++row, out += size_.width) memcpy(out, uv + size_t(stride_) * row, size_.width);
    }
    buffer->Unlock();
    if (!whole) winrt::throw_hresult(MF_E_BUFFERTOOSMALL);
}

}
