#include "app/h264_encoder.h"

#include "app/feed.h"
#include "core/camera_ids.h"

#include <codecapi.h>
#include <mferror.h>
#include <strmif.h>
#include <wmcodecdsp.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <set>

using winrt::check_hresult;
using winrt::com_ptr;

namespace deskcam {

namespace {
constexpr DWORD kAnswerMs = 500; // A GPU encoder takes a few milliseconds.
constexpr uint32_t kSecond = 10'000'000; // In Media Foundation's unit.
// A picture that is the same once more gets this fine. At 13, the finest step of one that moves, a pixel of small
// text is 0.7 of 255 from what was drawn, with the encoder of a GPU and with the one of Windows; here it is 0.4.
constexpr int kFinestStill = 8;

VARIANT Number(uint32_t v)
{
    VARIANT out{};
    out.vt = VT_UI4;
    out.ulVal = v;
    return out;
}
VARIANT Yes()
{
    VARIANT out{};
    out.vt = VT_BOOL;
    out.boolVal = VARIANT_TRUE;
    return out;
}

com_ptr<IMFSample> SampleOf(const std::vector<uint8_t>& nv12)
{
    com_ptr<IMFMediaBuffer> buffer;
    check_hresult(MFCreateMemoryBuffer(DWORD(nv12.size()), buffer.put()));
    BYTE* to = nullptr;
    check_hresult(buffer->Lock(&to, nullptr, nullptr));
    memcpy(to, nv12.data(), nv12.size());
    check_hresult(buffer->Unlock());
    check_hresult(buffer->SetCurrentLength(DWORD(nv12.size())));
    com_ptr<IMFSample> sample;
    check_hresult(MFCreateSample(sample.put()));
    check_hresult(sample->AddBuffer(buffer.get()));
    return sample;
}

// The encoders of the GPUs, the best first.
std::vector<com_ptr<IMFActivate>> GpuEncoders()
{
    const MFT_REGISTER_TYPE_INFO in{ MFMediaType_Video, MFVideoFormat_NV12 }, out{ MFMediaType_Video, MFVideoFormat_H264 };
    IMFActivate** list = nullptr;
    UINT32 count = 0;
    std::vector<com_ptr<IMFActivate>> found;
    if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &in, &out, &list, &count))) return found;
    for (UINT32 i = 0; i < count; ++i) found.emplace_back().attach(list[i]);
    CoTaskMemFree(list);
    return found;
}

std::wstring NameOf(IMFActivate* activate)
{
    wchar_t* text = nullptr;
    UINT32 length = 0;
    if (FAILED(activate->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &text, &length))) return L"GPU";
    std::wstring name(text, length);
    CoTaskMemFree(text);
    return name;
}

// GPU encoders that failed since the start of the program are not tried again: finding out takes time.
std::mutex g_lock;
std::set<std::wstring> g_unfit;

bool IsUnfit(const std::wstring& name)
{
    std::lock_guard hold(g_lock);
    return g_unfit.contains(name);
}
void SetUnfit(const std::wstring& name)
{
    std::lock_guard hold(g_lock);
    g_unfit.insert(name);
}
}

// Counts what the encoder says: it can take a picture, it has a frame.
struct H264Encoder::Events : winrt::implements<H264Encoder::Events, IMFAsyncCallback> {
    explicit Events(com_ptr<IMFMediaEventGenerator> from) : from_(std::move(from)) {}

    void Start() { check_hresult(from_->BeginGetEvent(this, nullptr)); }
    void Stop()
    {
        std::lock_guard hold(lock_);
        stopped_ = true;
    }
    void WaitFor(MediaEventType type)
    {
        const uint64_t end = GetTickCount64() + kAnswerMs;
        for (;;) {
            {
                std::lock_guard hold(lock_);
                check_hresult(error_);
                int& count = type == METransformNeedInput ? needInput_ : haveOutput_;
                if (count > 0) {
                    --count;
                    return;
                }
            }
            const uint64_t now = GetTickCount64();
            if (now >= end) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
            WaitForSingleObject(changed_.get(), DWORD(end - now));
        }
    }

    HRESULT __stdcall GetParameters(DWORD*, DWORD*) noexcept final { return E_NOTIMPL; }
    HRESULT __stdcall Invoke(IMFAsyncResult* result) noexcept final
    {
        com_ptr<IMFMediaEvent> event;
        MediaEventType type = MEUnknown;
        HRESULT status = S_OK;
        HRESULT hr = from_->EndGetEvent(result, event.put());
        if (SUCCEEDED(hr)) hr = event->GetType(&type);
        if (SUCCEEDED(hr) && type == MEError) hr = SUCCEEDED(event->GetStatus(&status)) && FAILED(status) ? status : E_FAIL;
        bool more = false;
        {
            std::lock_guard hold(lock_);
            if (FAILED(hr)) error_ = hr;
            if (type == METransformNeedInput) ++needInput_;
            if (type == METransformHaveOutput) ++haveOutput_;
            more = SUCCEEDED(hr) && !stopped_;
        }
        if (more) {
            hr = from_->BeginGetEvent(this, nullptr);
            std::lock_guard hold(lock_);
            if (FAILED(hr)) error_ = hr;
        }
        SetEvent(changed_.get());
        return S_OK;
    }

private:
    const com_ptr<IMFMediaEventGenerator> from_;
    const winrt::handle changed_{ winrt::check_pointer(CreateEventW(nullptr, FALSE, FALSE, nullptr)) };
    std::mutex lock_;
    int needInput_ = 0, haveOutput_ = 0;
    HRESULT error_ = S_OK;
    bool stopped_ = false;
};

H264Encoder::H264Encoder(Size size, uint32_t bitRate, Kind kind) : size_(size), bitRate_(bitRate)
{
    if (kind == Kind::Any) {
        for (const auto& activate : GpuEncoders()) {
            name_ = NameOf(activate.get());
            if (IsUnfit(name_)) continue;
            try {
                com_ptr<IMFTransform> transform;
                check_hresult(activate->ActivateObject(IID_PPV_ARGS(transform.put())));
                Open(std::move(transform), true);
                Try();
                onGpu_ = true;
                return;
            } catch (...) {
                OutputDebugStringW((L"DeskCam: not with " + name_ + L": " + std::wstring(winrt::to_message()) + L"\n").c_str());
                SetUnfit(name_);
                Shutdown();
            }
        }
    }
    if (kind != Kind::SoftwareAsBefore) {
        try {
            OpenSoftware(true);
            return;
        } catch (...) {
            OutputDebugStringW((L"DeskCam: Windows does not say how coarse a picture is: " + std::wstring(winrt::to_message()) + L"\n").c_str());
        }
    }
    OpenSoftware(false);
}

H264Encoder::~H264Encoder() { Shutdown(); }

void H264Encoder::OpenSoftware(bool saysHowCoarse)
{
    Shutdown();
    name_ = L"Windows";
    // It looks for what moved only close by: text that scrolled 18 lines of pixels up, which is 3 pictures, it does
    // not find again, and the frame costs what a whole new picture does. The encoder of the one GPU that was tried
    // found it after 6 pictures.
    searchesNear_ = true;
    Open(winrt::create_instance<IMFTransform>(CLSID_MSH264EncoderMFT, CLSCTX_INPROC_SERVER), saysHowCoarse);
    if (!saysHowCoarse) {
        // So that it recovers from one hard picture in a third of a second.
        VARIANT buffer = Number(bitRate_ / 10 * 3);
        codec_->SetValue(&CODECAPI_AVEncCommonBufferSize, &buffer);
    }
    Try();
}

com_ptr<IMFMediaType> H264Encoder::Type(const GUID& subtype) const
{
    com_ptr<IMFMediaType> t;
    check_hresult(MFCreateMediaType(t.put()));
    check_hresult(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check_hresult(t->SetGUID(MF_MT_SUBTYPE, subtype));
    check_hresult(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    check_hresult(MFSetAttributeSize(t.get(), MF_MT_FRAME_SIZE, size_.width, size_.height));
    check_hresult(MFSetAttributeRatio(t.get(), MF_MT_FRAME_RATE, kFramesPerSecond, 1));
    check_hresult(MFSetAttributeRatio(t.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    check_hresult(t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709));
    check_hresult(t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709));
    check_hresult(t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709));
    check_hresult(t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
    return t;
}

void H264Encoder::Open(com_ptr<IMFTransform> transform, bool saysHowCoarse)
{
    transform_ = std::move(transform);
    if (saysHowCoarse) how_.emplace(bitRate_, searchesNear_, kFinestStill);
    else how_.reset();
    com_ptr<IMFAttributes> options;
    if (SUCCEEDED(transform_->GetAttributes(options.put())) && MFGetAttributeUINT32(options.get(), MF_TRANSFORM_ASYNC, FALSE)) {
        check_hresult(options->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE));
        events_ = winrt::make_self<Events>(transform_.as<IMFMediaEventGenerator>());
    }

    // Before the types, or some encoders do not take them. An encoder that ignores one is found out by Try.
    codec_ = transform_.as<ICodecAPI>();
    const auto set = [&](const GUID& what, VARIANT value) { codec_->SetValue(&what, &value); };
    set(CODECAPI_AVLowLatencyMode, Yes()); // One frame in, one out.
    // Quality: the encoder makes each picture as coarse as it is told, and does not look at the bit rate. This too
    // only counts before the types are set.
    set(CODECAPI_AVEncCommonRateControlMode, Number(saysHowCoarse ? eAVEncCommonRateControlMode_Quality : eAVEncCommonRateControlMode_CBR));
    set(CODECAPI_AVEncCommonMeanBitRate, Number(bitRate_));
    set(CODECAPI_AVEncMPVDefaultBPictureCount, Number(0));
    set(CODECAPI_AVEncMPVGOPSize, Number(kFramesPerSecond * 3600)); // Key frames only when asked for: TCP loses nothing.

    const auto output = Type(MFVideoFormat_H264);
    check_hresult(output->SetUINT32(MF_MT_AVG_BITRATE, bitRate_));
    check_hresult(output->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High));
    check_hresult(transform_->SetOutputType(0, output.get(), 0));
    check_hresult(transform_->SetInputType(0, Type(MFVideoFormat_NV12).get(), 0));
    if (events_) events_->Start();
    check_hresult(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
    check_hresult(transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
}

void H264Encoder::Shutdown() noexcept
{
    if (events_) events_->Stop();
    if (transform_) {
        transform_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        if (const auto closing = transform_.try_as<IMFShutdown>()) closing->Shutdown();
    }
    events_ = nullptr;
    codec_ = nullptr;
    transform_ = nullptr;
    parameters_.clear();
    firstTime_ = -1;
    startAt_ = 0;
    lastAt_ = -1;
    told_ = -1;
}

// Pictures that are thrown away. Two make it ready, and show that it gives each frame at once, by the rules of the
// protocol, and a key frame when asked. Two more show that it makes a picture as coarse as it is told: some encoders
// take the number and do nothing with it.
void H264Encoder::Try()
{
    if (how_) Tell(Coarseness::kFirst);
    const auto black = BlackNv12(size_);
    uint64_t time = 0;
    for (int i = 0; i < 2; ++i, time += 33'333) {
        bool key = true;
        Once(black, time, key);
    }
    if (how_) {
        // Dots in the upper quarter, each another: there is no cheap way to encode them.
        auto dots = black;
        uint32_t dot = 1;
        for (size_t i = 0; i < size_t(size_.width) * size_.height / 4; ++i) dots[i] = uint8_t((dot = dot * 1664525 + 1013904223) >> 24);
        size_t bytes[2]{};
        for (int i = 0; i < 2; ++i, time += 33'333) {
            bool key = true;
            Tell(i ? 26 : 46);
            bytes[i] = Once(dots, time, key).size();
        }
        if (bytes[1] < bytes[0] * 2) winrt::throw_hresult(E_NOTIMPL);
        how_.emplace(bitRate_, searchesNear_, kFinestStill);
    }
    firstTime_ = -1;
    startAt_ = kSecond; // After those.
}

void H264Encoder::Tell(int step)
{
    if (step == told_) return;
    VARIANT value{};
    value.vt = VT_UI8;
    value.ullVal = uint64_t(step);
    check_hresult(codec_->SetValue(&CODECAPI_AVEncVideoEncodeQP, &value));
    told_ = step;
}

void H264Encoder::SetBitRate(uint32_t bits)
{
    const bool less = bits < bitRate_;
    if (bits == bitRate_) return;
    bitRate_ = bits;
    if (how_) return how_->SetBitRate(bits); // From the next picture on.
    if (less && !onGpu_) return OpenSoftware(false); // It would take 4 seconds to get there. Opening takes 10 ms.
    VARIANT value = Number(bits);
    codec_->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &value);
}

Bytes H264Encoder::Encode(const std::vector<uint8_t>& nv12, uint64_t microseconds, bool& key, size_t most, bool coarsest, bool same)
{
    if (!how_) return Once(nv12, microseconds, key);
    how_->Next(microseconds, most, coarsest, same);
    Tell(how_->Step());
    Bytes data = Once(nv12, microseconds, key);
    // Too large: the same picture again, coarser. The first try is never sent, but the encoder builds on it, so only
    // a key frame is right now.
    for (int tries = 0; how_->Again(data.size(), key, most, tries); ++tries) {
        Tell(how_->Step());
        key = true;
        data = Once(nv12, microseconds, key);
    }
    how_->Made(data.size(), key);
    return data;
}

Bytes H264Encoder::Once(const std::vector<uint8_t>& nv12, uint64_t microseconds, bool& key)
{
    const bool wanted = key || firstTime_ < 0; // Whoever decodes it has seen nothing of this encoder yet.
    if (nv12.size() != Nv12Bytes(size_)) winrt::throw_hresult(E_INVALIDARG);
    if (wanted) {
        VARIANT value = Number(1);
        codec_->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &value);
    }
    if (firstTime_ < 0) firstTime_ = int64_t(microseconds);
    const auto sample = SampleOf(nv12);
    // Later than the one before, also when the same picture is encoded again.
    lastAt_ = std::max(startAt_ + (int64_t(microseconds) - firstTime_) * 10, lastAt_ + 10);
    check_hresult(sample->SetSampleTime(lastAt_));
    check_hresult(sample->SetSampleDuration(kSecond / kFramesPerSecond));
    if (events_) events_->WaitFor(METransformNeedInput);
    check_hresult(transform_->ProcessInput(0, sample.get(), 0));
    Bytes data = Tidy(Take(key), key);
    if (wanted && !key) winrt::throw_hresult(MF_E_UNEXPECTED);
    try {
        CheckPicture(data, key, size_);
    } catch (const ProtocolError&) {
        winrt::throw_hresult(MF_E_INVALID_STREAM_DATA);
    }
    return data;
}

// Without the filler that AMD's encoder adds up to the full bit rate, which makes a decoder wait too. And with the
// SPS and PPS in every key frame: some encoders write them only once.
Bytes H264Encoder::Tidy(const Bytes& data, bool key)
{
    std::vector<size_t> starts;
    for (size_t i = 0; i + 3 < data.size(); ++i)
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) starts.push_back(i && data[i - 1] == 0 ? i - 1 : i);
    Bytes out, parameters;
    out.reserve(data.size());
    for (size_t n = 0; n < starts.size(); ++n) {
        const auto from = data.begin() + ptrdiff_t(starts[n]);
        const auto to = n + 1 < starts.size() ? data.begin() + ptrdiff_t(starts[n + 1]) : data.end();
        const int type = *(std::find(from, to, uint8_t(1)) + 1) & 31;
        if (type == 12) continue;
        if (type == 7 || type == 8) parameters.insert(parameters.end(), from, to);
        out.insert(out.end(), from, to);
    }
    if (!parameters.empty()) parameters_ = std::move(parameters);
    else if (key) out.insert(out.begin(), parameters_.begin(), parameters_.end());
    return out;
}

Bytes H264Encoder::Take(bool& key)
{
    for (int changes = 0;;) {
        if (events_) events_->WaitFor(METransformHaveOutput);
        MFT_OUTPUT_STREAM_INFO info{};
        check_hresult(transform_->GetOutputStreamInfo(0, &info));
        MFT_OUTPUT_DATA_BUFFER output{};
        com_ptr<IMFSample> sample;
        if (!(info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES))) {
            com_ptr<IMFMediaBuffer> buffer;
            check_hresult(MFCreateSample(sample.put()));
            check_hresult(MFCreateMemoryBuffer(std::max<DWORD>(info.cbSize, kMaxFrameBody), buffer.put()));
            check_hresult(sample->AddBuffer(buffer.get()));
            output.pSample = sample.get();
        }
        DWORD status = 0;
        const HRESULT hr = transform_->ProcessOutput(0, 1, &output, &status);
        com_ptr<IMFCollection> made;
        made.attach(output.pEvents);
        if (!sample) sample.attach(output.pSample); // The encoder made it.
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE && ++changes < 4) {
            com_ptr<IMFMediaType> type;
            check_hresult(transform_->GetOutputAvailableType(0, 0, type.put()));
            check_hresult(transform_->SetOutputType(0, type.get(), 0));
            continue;
        }
        check_hresult(hr);

        com_ptr<IMFMediaBuffer> buffer;
        check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
        BYTE* data = nullptr;
        DWORD length = 0;
        check_hresult(buffer->Lock(&data, nullptr, &length));
        Bytes bytes(data, data + length);
        buffer->Unlock();
        key = MFGetAttributeUINT32(sample.get(), MFSampleExtension_CleanPoint, FALSE) != 0;
        return bytes;
    }
}

}
