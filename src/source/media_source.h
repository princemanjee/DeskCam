// The DeskCam media source: one video stream, NV12, one resolution, 30 fps.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mferror.h>
#include <ks.h>
#include <ksproxy.h>

#include "core/geometry.h"

#include <mutex>
#include <string>

// Let QueryInterface answer for the base interfaces too.
namespace winrt {
template <> inline bool is_guid_of<IMFActivate>(guid const& id) noexcept
{
    return is_guid_of<IMFActivate, IMFAttributes>(id);
}
template <> inline bool is_guid_of<IMFMediaSourceEx>(guid const& id) noexcept
{
    return is_guid_of<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>(id);
}
template <> inline bool is_guid_of<IMFMediaStream2>(guid const& id) noexcept
{
    return is_guid_of<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator>(id);
}
}

namespace deskcam {

struct SourceConfig {
    std::wstring userSid;
    Size size;
};

struct MediaStream;

struct MediaSource : winrt::implements<MediaSource, IMFMediaSourceEx, IMFGetService, IKsControl> {
    MediaSource(IMFAttributes* activateAttributes, const SourceConfig& config);

    // IMFMediaEventGenerator
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override;
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID ext, HRESULT status, const PROPVARIANT* value) override;

    // IMFMediaSource
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** out) override;
    STDMETHODIMP GetCharacteristics(DWORD* out) override;
    STDMETHODIMP Pause() override;
    STDMETHODIMP Shutdown() override;
    STDMETHODIMP Start(IMFPresentationDescriptor* pd, const GUID* format, const PROPVARIANT* position) override;
    STDMETHODIMP Stop() override;

    // IMFMediaSourceEx
    STDMETHODIMP GetSourceAttributes(IMFAttributes** out) override;
    STDMETHODIMP GetStreamAttributes(DWORD id, IMFAttributes** out) override;
    STDMETHODIMP SetD3DManager(IUnknown* manager) override;

    // IMFGetService
    STDMETHODIMP GetService(REFGUID service, REFIID iid, void** out) override;

    // IKsControl
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* returned) override;
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* returned) override;
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* returned) override;

private:
    std::mutex lock_;
    bool shutdown_ = false;
    bool announced_ = false;
    winrt::com_ptr<IMFMediaEventQueue> events_;
    winrt::com_ptr<IMFAttributes> attributes_;
    winrt::com_ptr<IMFPresentationDescriptor> descriptor_;
    winrt::com_ptr<MediaStream> stream_;
};

}
