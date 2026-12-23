#include "source/media_source.h"

#include "source/media_stream.h"

#include <ksmedia.h>
#include <mfsensorgroup.h> // needs ks headers first

using winrt::check_hresult;
using winrt::com_ptr;

namespace deskcam {

MediaSource::MediaSource(IMFAttributes* activateAttributes, const SourceConfig& config)
{
    check_hresult(MFCreateEventQueue(events_.put()));
    check_hresult(MFCreateAttributes(attributes_.put(), 8));
    check_hresult(activateAttributes->CopyAllItems(attributes_.get()));

    com_ptr<IMFSensorProfileCollection> profiles;
    com_ptr<IMFSensorProfile> profile;
    check_hresult(MFCreateSensorProfileCollection(profiles.put()));
    check_hresult(MFCreateSensorProfile(KSCAMERAPROFILE_Legacy, 0, nullptr, profile.put()));
    check_hresult(profile->AddProfileFilter(MediaStream::kId, L"((RES==;FRT<=30,1;SUT==))"));
    check_hresult(profiles->AddProfile(profile.get()));
    check_hresult(attributes_->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, profiles.get()));

    stream_ = winrt::make_self<MediaStream>(config);
    stream_->SetSource(this);

    IMFStreamDescriptor* streams[] = { stream_->Descriptor() };
    check_hresult(MFCreatePresentationDescriptor(1, streams, descriptor_.put()));
    check_hresult(descriptor_->SelectStream(0));
}

// IMFMediaEventGenerator. The queue has its own lock and answers MF_E_SHUTDOWN by itself.

STDMETHODIMP MediaSource::GetEvent(DWORD flags, IMFMediaEvent** event) { return events_->GetEvent(flags, event); }
STDMETHODIMP MediaSource::BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state) { return events_->BeginGetEvent(cb, state); }
STDMETHODIMP MediaSource::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) { return events_->EndGetEvent(result, event); }
STDMETHODIMP MediaSource::QueueEvent(MediaEventType type, REFGUID ext, HRESULT status, const PROPVARIANT* value)
{
    return events_->QueueEventParamVar(type, ext, status, value);
}

// IMFMediaSource

STDMETHODIMP MediaSource::CreatePresentationDescriptor(IMFPresentationDescriptor** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    return descriptor_->Clone(out);
}

STDMETHODIMP MediaSource::GetCharacteristics(DWORD* out)
{
    if (!out) return E_POINTER;
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    *out = MFMEDIASOURCE_IS_LIVE;
    return S_OK;
}

STDMETHODIMP MediaSource::Pause() { return MF_E_INVALID_STATE_TRANSITION; }

STDMETHODIMP MediaSource::Start(IMFPresentationDescriptor* pd, const GUID* format, const PROPVARIANT* position)
try {
    if (!pd || !position) return E_INVALIDARG;
    if (format && *format != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
    if (position->vt != VT_EMPTY && position->vt != VT_I8) return E_INVALIDARG;

    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;

    DWORD count = 0;
    check_hresult(pd->GetStreamDescriptorCount(&count));
    if (count != 1) return E_INVALIDARG;
    BOOL selected = FALSE;
    com_ptr<IMFStreamDescriptor> wanted;
    check_hresult(pd->GetStreamDescriptorByIndex(0, &selected, wanted.put()));

    PROPVARIANT now;
    PropVariantInit(&now);
    now.vt = VT_I8;
    now.hVal.QuadPart = MFGetSystemTime();

    if (selected) {
        auto stream = stream_.as<IMFMediaStream>();
        check_hresult(events_->QueueEventParamUnk(
            announced_ ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK, stream.get()));
        announced_ = true;
        stream_->Start();
    } else {
        stream_->Stop(true);
    }
    check_hresult(events_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &now));
    return S_OK;
} catch (...) {
    return winrt::to_hresult();
}

STDMETHODIMP MediaSource::Stop()
{
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    stream_->Stop(true);
    return events_->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
}

STDMETHODIMP MediaSource::Shutdown()
{
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    shutdown_ = true;
    stream_->Shutdown();
    events_->Shutdown();
    return S_OK;
}

// IMFMediaSourceEx

STDMETHODIMP MediaSource::GetSourceAttributes(IMFAttributes** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    attributes_.copy_to(out);
    return S_OK;
}

STDMETHODIMP MediaSource::GetStreamAttributes(DWORD id, IMFAttributes** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    std::lock_guard hold(lock_);
    if (shutdown_) return MF_E_SHUTDOWN;
    if (id != MediaStream::kId) return MF_E_INVALIDSTREAMNUMBER;
    stream_->Attributes()->AddRef();
    *out = stream_->Attributes();
    return S_OK;
}

STDMETHODIMP MediaSource::SetD3DManager(IUnknown*) { return S_OK; } // Samples are in system memory.

// IMFGetService

STDMETHODIMP MediaSource::GetService(REFGUID, REFIID, void** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    return MF_E_UNSUPPORTED_SERVICE;
}

// IKsControl: the camera has no controls.

STDMETHODIMP MediaSource::KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG*) { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
STDMETHODIMP MediaSource::KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG*) { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }
STDMETHODIMP MediaSource::KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG*) { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }

}
