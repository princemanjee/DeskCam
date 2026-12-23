#pragma once
#include "source/media_source.h"

#include <condition_variable>
#include <deque>
#include <thread>

namespace deskcam {

struct MediaStream : winrt::implements<MediaStream, IMFMediaStream2, IKsControl> {
    static constexpr DWORD kId = 0;

    explicit MediaStream(const SourceConfig& config);
    ~MediaStream();

    // Called by the source, under its lock.
    void SetSource(MediaSource* source) { source_ = source; }
    IMFStreamDescriptor* Descriptor() const { return descriptor_.get(); }
    IMFAttributes* Attributes() const { return attributes_.get(); }
    void Start();
    void Stop(bool announce);
    void Shutdown();

    // IMFMediaEventGenerator
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override;
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID ext, HRESULT status, const PROPVARIANT* value) override;

    // IMFMediaStream
    STDMETHODIMP GetMediaSource(IMFMediaSource** out) override;
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** out) override;
    STDMETHODIMP RequestSample(IUnknown* token) override;

    // IMFMediaStream2
    STDMETHODIMP SetStreamState(MF_STREAM_STATE state) override;
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* state) override;

    // IKsControl
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* returned) override;
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* returned) override;
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* returned) override;

private:
    void Deliver(std::stop_token stop);
    winrt::com_ptr<IMFSample> MakeSample(class FrameReader* reader);

    const SourceConfig config_;
    winrt::com_ptr<IMFMediaEventQueue> events_;
    winrt::com_ptr<IMFAttributes> attributes_;
    winrt::com_ptr<IMFStreamDescriptor> descriptor_;

    std::mutex lock_;
    std::condition_variable_any wake_;
    MediaSource* source_ = nullptr; // Cleared at shutdown; the source owns the stream.
    MF_STREAM_STATE state_ = MF_STREAM_STATE_STOPPED;
    bool shutdown_ = false;
    std::deque<winrt::com_ptr<IUnknown>> requests_; // One token (or null) per wanted sample.
    std::jthread worker_;
};

}
