#include "source/media_stream.h"

#include "core/camera_ids.h"
#include "core/frame_channel.h"

#include <ksmedia.h>

#include <chrono>
#include <cstring>

using winrt::check_hresult;
using winrt::com_ptr;

namespace deskcam {

namespace {
constexpr LONGLONG kFrameTicks = 10'000'000 / kFramesPerSecond; // 100 ns units

com_ptr<IMFMediaType> MakeMediaType(Size s)
{
    com_ptr<IMFMediaType> t;
    check_hresult(MFCreateMediaType(t.put()));
    check_hresult(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    check_hresult(t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
    check_hresult(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    check_hresult(t->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
    check_hresult(t->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE));
    check_hresult(t->SetUINT32(MF_MT_SAMPLE_SIZE, Nv12Bytes(s)));
    check_hresult(t->SetUINT32(MF_MT_DEFAULT_STRIDE, s.width));
    check_hresult(t->SetUINT32(MF_MT_AVG_BITRATE, Nv12Bytes(s) * 8 * kFramesPerSecond));
    check_hresult(t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
    check_hresult(t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709));
    check_hresult(t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709));
    check_hresult(t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709));
    check_hresult(MFSetAttributeSize(t.get(), MF_MT_FRAME_SIZE, s.width, s.height));
    check_hresult(MFSetAttributeRatio(t.get(), MF_MT_FRAME_RATE, kFramesPerSecond, 1));
    check_hresult(MFSetAttributeRatio(t.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    return t;
}
}

MediaStream::MediaStream(const SourceConfig& config) : config_(config)
{
    check_hresult(MFCreateEventQueue(events_.put()));

    check_hresult(MFCreateAttributes(attributes_.put(), 4));
    check_hresult(attributes_->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE));
    check_hresult(attributes_->SetUINT32(MF_DEVICESTREAM_STREAM_ID, kId));
    check_hresult(attributes_->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1));
    check_hresult(attributes_->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color));

    auto type = MakeMediaType(config.size);
    IMFMediaType* types[] = { type.get() };
    check_hresult(MFCreateStreamDescriptor(kId, 1, types, descriptor_.put()));
    com_ptr<IMFMediaTypeHandler> handler;
    check_hresult(descriptor_->GetMediaTypeHandler(handler.put()));
    check_hresult(handler->SetCurrentMediaType(type.get()));
}

MediaStream::~MediaStream() { Shutdown(); }

void MediaStream::Start()
{
    {
        std::lock_guard hold(lock_);
        if (shutdown_) winrt::throw_hresult(MF_E_SHUTDOWN);
        state_ = MF_STREAM_STATE_RUNNING;
    }
    if (!worker_.joinable()) worker_ = std::jthread([this](std::stop_token stop) { Deliver(stop); });
    check_hresult(events_->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr));
}

void MediaStream::Stop(bool announce)
{
    {
        std::lock_guard hold(lock_);
        state_ = MF_STREAM_STATE_STOPPED;
        requests_.clear();
    }
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
    if (announce) events_->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
}

void MediaStream::Shutdown()
{
    {
        std::lock_guard hold(lock_);
        if (shutdown_) return;
        shutdown_ = true;
        source_ = nullptr;
    }
    Stop(false);
    events_->Shutdown();
}

// Hands out one sample per request, never faster than the frame rate. The newest
// picture is repeated when the source window has not changed.
void MediaStream::Deliver(std::stop_token stop)
{
    using clock = std::chrono::steady_clock;
    constexpr auto kInterval = std::chrono::nanoseconds(kFrameTicks * 100);

    std::unique_ptr<FrameReader> reader = FrameReader::Create(config_.userSid, config_.size);
    auto due = clock::now();

    while (!stop.stop_requested()) {
        com_ptr<IUnknown> token;
        {
            std::unique_lock hold(lock_);
            if (!wake_.wait(hold, stop, [&] { return !requests_.empty(); })) return;
            // Stopping ends this wait at once; nothing else signals while a frame is due.
            wake_.wait_until(hold, stop, due, [] { return false; });
            if (stop.stop_requested()) return;
            if (requests_.empty()) continue;
            token = std::move(requests_.front());
            requests_.pop_front();
        }
        due = std::max(due + kInterval, clock::now());

        try {
            auto sample = MakeSample(reader.get());
            if (token) check_hresult(sample->SetUnknown(MFSampleExtension_Token, token.get()));
            check_hresult(events_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.get()));
        } catch (...) {
            events_->QueueEventParamVar(MEError, GUID_NULL, winrt::to_hresult(), nullptr);
            return;
        }
    }
}

com_ptr<IMFSample> MediaStream::MakeSample(FrameReader* reader)
{
    const Size s = config_.size;
    com_ptr<IMFMediaBuffer> buffer;
    check_hresult(MFCreateMemoryBuffer(Nv12Bytes(s), buffer.put()));
    BYTE* data = nullptr;
    check_hresult(buffer->Lock(&data, nullptr, nullptr));
    if (!reader || !reader->Read(data)) {
        memset(data, 16, s.width * s.height); // Black.
        memset(data + s.width * s.height, 128, s.width * s.height / 2);
    }
    check_hresult(buffer->Unlock());
    check_hresult(buffer->SetCurrentLength(Nv12Bytes(s)));

    com_ptr<IMFSample> sample;
    check_hresult(MFCreateSample(sample.put()));
    check_hresult(sample->AddBuffer(buffer.get()));
    check_hresult(sample->SetSampleTime(MFGetSystemTime()));
    check_hresult(sample->SetSampleDuration(kFrameTicks));
    return sample;
}

// IMFMediaEventGenerator

STDMETHODIMP MediaStream::GetEvent(DWORD flags, IMFMediaEvent** event) { return events_->GetEvent(flags, event); }
STDMETHODIMP MediaStream::BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state) { return events_->BeginGetEvent(cb, state); }
STDMETHODIMP MediaStream::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) { return events_->EndGetEvent(result, event); }
STDMETHODIMP MediaStream::QueueEvent(MediaEventType type, REFGUID ext, HRESULT status, const PROPVARIANT* value)
{
    return events_->QueueEventParamVar(type, ext, status, value);
}

// IMFMediaStream

STDMETHODIMP MediaStream::GetMediaSource(IMFMediaSource** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    std::lock_guard hold(lock_);
    if (!source_) return MF_E_SHUTDOWN;
    source_->AddRef();
    *out = source_;
    return S_OK;
}

STDMETHODIMP MediaStream::GetStreamDescriptor(IMFStreamDescriptor** out)
{
    if (!out) return E_POINTER;
    descriptor_.copy_to(out);
    return S_OK;
}

STDMETHODIMP MediaStream::RequestSample(IUnknown* token)
{
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    if (state_ != MF_STREAM_STATE_RUNNING) return MF_E_INVALIDREQUEST;
    com_ptr<IUnknown> held;
    held.copy_from(token);
    requests_.push_back(std::move(held));
    wake_.notify_one();
    return S_OK;
}

// IMFMediaStream2

STDMETHODIMP MediaStream::SetStreamState(MF_STREAM_STATE state)
{
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    if (state != MF_STREAM_STATE_RUNNING && state != MF_STREAM_STATE_PAUSED && state != MF_STREAM_STATE_STOPPED)
        return MF_E_INVALID_STATE_TRANSITION;
    // The worker belongs to Start and Stop; here only requests are let in or kept out.
    if (!worker_.joinable() && state != MF_STREAM_STATE_STOPPED) return MF_E_INVALID_STATE_TRANSITION;
    state_ = state;
    if (state == MF_STREAM_STATE_STOPPED) requests_.clear();
    return S_OK;
}

STDMETHODIMP MediaStream::GetStreamState(MF_STREAM_STATE* state)
{
    if (!state) return E_POINTER;
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    *state = state_;
    return S_OK;
}

// IKsControl: the camera has no controls.

STDMETHODIMP MediaStream::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
STDMETHODIMP MediaStream::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
STDMETHODIMP MediaStream::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }

}
