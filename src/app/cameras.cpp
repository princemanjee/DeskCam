#include "app/cameras.h"

#include "core/camera_format.h"

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <optional>

using winrt::check_hresult;
using winrt::com_ptr;

namespace deskcam {

namespace {
constexpr DWORD kStream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

com_ptr<IMFAttributes> VideoDevices(UINT32 more)
{
    com_ptr<IMFAttributes> a;
    check_hresult(MFCreateAttributes(a.put(), 1 + more));
    check_hresult(a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID));
    return a;
}

bool IsCompressed(const GUID& type)
{
    for (const GUID& plain : { MFVideoFormat_NV12, MFVideoFormat_YUY2, MFVideoFormat_UYVY, MFVideoFormat_I420, MFVideoFormat_IYUV,
             MFVideoFormat_YV12, MFVideoFormat_RGB32, MFVideoFormat_ARGB32, MFVideoFormat_RGB24, MFVideoFormat_P010 })
        if (type == plain) return false;
    return true;
}

// Takes what the Source Reader calls back with. One picture is asked for at a time.
struct Samples : winrt::implements<Samples, IMFSourceReaderCallback> {
    STDMETHODIMP OnReadSample(HRESULT status, DWORD, DWORD flags, LONGLONG, IMFSample* sample) override
    {
        {
            std::lock_guard hold(lock_);
            status_ = status;
            flags_ = flags;
            sample_.copy_from(sample);
            arrived_ = true;
        }
        wake_.notify_all();
        return S_OK;
    }
    STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

    bool Take(DWORD ms, HRESULT& status, DWORD& flags, com_ptr<IMFSample>& sample)
    {
        std::unique_lock hold(lock_);
        if (!wake_.wait_for(hold, std::chrono::milliseconds(ms), [&] { return arrived_; })) return false;
        arrived_ = false;
        status = status_;
        flags = flags_;
        sample = std::move(sample_);
        return true;
    }

private:
    std::mutex lock_;
    std::condition_variable wake_;
    bool arrived_ = false;
    HRESULT status_ = S_OK;
    DWORD flags_ = 0;
    com_ptr<IMFSample> sample_;
};

class MediaFoundationCamera : public OpenedCamera {
public:
    MediaFoundationCamera(const std::wstring& link, Size frame)
    {
        const auto which = VideoDevices(1);
        check_hresult(which->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str()));
        check_hresult(MFCreateDeviceSource(which.get(), source_.put()));
        try {
            com_ptr<IMFAttributes> how;
            check_hresult(MFCreateAttributes(how.put(), 3));
            check_hresult(how->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, samples_.get()));
            check_hresult(how->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE));
            check_hresult(how->SetUINT32(MF_LOW_LATENCY, TRUE));
            com_ptr<IMFSourceReader> reader;
            check_hresult(MFCreateSourceReaderFromMediaSource(source_.get(), how.get(), reader.put()));
            reader_ = reader.as<IMFSourceReaderEx>();
            check_hresult(reader_->SetStreamSelection(DWORD(MF_SOURCE_READER_ALL_STREAMS), FALSE));
            check_hresult(reader_->SetStreamSelection(kStream, TRUE));
            ReadFormats();
            ChooseFormat(frame);
        } catch (...) {
            Close();
            throw;
        }
    }
    ~MediaFoundationCamera() override { Close(); }

    bool Suits(Size frame) const override { return BestFormat(formats_, frame) == chosen_; }

    bool Read(CameraPicture& into, DWORD ms) override
    {
        if (!asked_) check_hresult(reader_->ReadSample(kStream, 0, nullptr, nullptr, nullptr, nullptr));
        asked_ = true;
        HRESULT status = S_OK;
        DWORD flags = 0;
        com_ptr<IMFSample> sample;
        if (!samples_->Take(ms, status, flags, sample)) return false;
        asked_ = false;
        check_hresult(status);
        if (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM)) winrt::throw_hresult(MF_E_END_OF_STREAM);
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) ReadLayout();
        if (!sample) return false;
        Copy(sample.get(), into);
        return true;
    }

private:
    void Close() noexcept
    {
        reader_ = nullptr;
        if (source_) source_->Shutdown();
        source_ = nullptr;
    }

    void ReadFormats()
    {
        for (DWORD i = 0;; ++i) {
            com_ptr<IMFMediaType> type;
            const HRESULT hr = reader_->GetNativeMediaType(kStream, i, type.put());
            if (hr == MF_E_NO_MORE_TYPES) return;
            check_hresult(hr);
            CameraFormat f;
            GUID kind{};
            UINT32 pictures = 0, seconds = 0;
            if (FAILED(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &f.size.width, &f.size.height)) || FAILED(type->GetGUID(MF_MT_SUBTYPE, &kind))) continue;
            if (SUCCEEDED(MFGetAttributeRatio(type.get(), MF_MT_FRAME_RATE, &pictures, &seconds)) && seconds) f.rate = double(pictures) / seconds;
            f.compressed = IsCompressed(kind);
            formats_.push_back(f);
            types_.push_back(type);
        }
    }

    // The best format that Windows can turn into RGB.
    void ChooseFormat(Size frame)
    {
        HRESULT why = MF_E_INVALIDMEDIATYPE;
        while (const auto best = BestFormat(formats_, frame)) {
            why = TryFormat(types_[*best].get(), formats_[*best].size);
            if (SUCCEEDED(why)) {
                chosen_ = best;
                return ReadLayout();
            }
            formats_.erase(formats_.begin() + ptrdiff_t(*best));
            types_.erase(types_.begin() + ptrdiff_t(*best));
        }
        winrt::throw_hresult(why);
    }

    HRESULT TryFormat(IMFMediaType* native, Size size)
    {
        DWORD flags = 0;
        HRESULT hr = reader_->SetNativeMediaType(kStream, native, &flags);
        if (FAILED(hr)) return hr;
        com_ptr<IMFMediaType> rgb;
        check_hresult(MFCreateMediaType(rgb.put()));
        check_hresult(rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        check_hresult(rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32));
        check_hresult(rgb->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
        check_hresult(MFSetAttributeSize(rgb.get(), MF_MT_FRAME_SIZE, size.width, size.height));
        return reader_->SetCurrentMediaType(kStream, nullptr, rgb.get());
    }

    void ReadLayout()
    {
        com_ptr<IMFMediaType> now;
        check_hresult(reader_->GetCurrentMediaType(kStream, now.put()));
        check_hresult(MFGetAttributeSize(now.get(), MF_MT_FRAME_SIZE, &size_.width, &size_.height));
        UINT32 stride = 0;
        if (SUCCEEDED(now->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride))) stride_ = LONG(stride);
        else check_hresult(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, size_.width, &stride_));
    }

    void Copy(IMFSample* sample, CameraPicture& into) const
    {
        com_ptr<IMFMediaBuffer> buffer;
        check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
        // Such a buffer knows itself which row is the top one. It need not be as the media type says.
        if (const auto rows = buffer.try_as<IMF2DBuffer>()) {
            BYTE* top = nullptr;
            LONG pitch = 0;
            check_hresult(rows->Lock2D(&top, &pitch));
            const bool whole = CopyRows(top, pitch, into);
            rows->Unlock2D();
            if (!whole) winrt::throw_hresult(MF_E_BUFFERTOOSMALL);
            return;
        }
        BYTE* data = nullptr;
        DWORD length = 0;
        check_hresult(buffer->Lock(&data, nullptr, &length));
        // With a negative stride the bottom row comes first in memory.
        const size_t below = size_t(std::abs(stride_)) * (size_.height - 1);
        const bool whole = length >= below + size_t(size_.width) * 4 && CopyRows(stride_ < 0 ? data + below : data, stride_, into);
        buffer->Unlock();
        if (!whole) winrt::throw_hresult(MF_E_BUFFERTOOSMALL);
    }

    bool CopyRows(const BYTE* top, LONG pitch, CameraPicture& into) const
    {
        const size_t row = size_t(size_.width) * 4;
        if (size_t(std::abs(pitch)) < row) return false;
        into.size = size_;
        into.bgra.resize(row * size_.height);
        for (uint32_t y = 0; y < size_.height; ++y) {
            auto* to = reinterpret_cast<uint32_t*>(into.bgra.data() + row * y);
            memcpy(to, top + ptrdiff_t(pitch) * ptrdiff_t(y), row);
            for (uint32_t x = 0; x < size_.width; ++x) to[x] |= 0xFF000000; // The fourth byte is not set.
        }
        return true;
    }

    const winrt::com_ptr<Samples> samples_ = winrt::make_self<Samples>();
    com_ptr<IMFMediaSource> source_;
    com_ptr<IMFSourceReaderEx> reader_;
    std::vector<CameraFormat> formats_;
    std::vector<com_ptr<IMFMediaType>> types_; // Of formats_, in the same order.
    std::optional<size_t> chosen_;
    Size size_;
    LONG stride_ = 0;
    bool asked_ = false;
};

struct Listed {
    std::wstring link, name;
};

// Empty when Windows gives no list.
std::optional<std::vector<Listed>> AskWindows()
{
    try {
        IMFActivate** devices = nullptr;
        UINT32 count = 0;
        check_hresult(MFEnumDeviceSources(VideoDevices(0).get(), &devices, &count));
        std::vector<Listed> all;
        for (UINT32 i = 0; i < count; ++i) {
            com_ptr<IMFActivate> device;
            device.attach(devices[i]);
            const auto text = [&](const GUID& key) {
                wchar_t* value = nullptr;
                UINT32 length = 0;
                if (FAILED(device->GetAllocatedString(key, &value, &length))) return std::wstring();
                std::wstring copy(value, length);
                CoTaskMemFree(value);
                return copy;
            };
            all.push_back({ text(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK), text(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME) });
        }
        CoTaskMemFree(devices);
        return all;
    } catch (const winrt::hresult_error&) {
        return std::nullopt;
    }
}

bool SameLink(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

struct Registry {
    std::mutex listing; // One list at a time, so that an old one cannot take away a camera of a newer one.
    std::vector<std::shared_ptr<Camera>> known;
    std::mutex lock;
    std::function<void()> changed;
};
// Never destroyed: the thread of a camera that hangs may outlive everything else.
Registry& All()
{
    static auto& all = *new Registry;
    return all;
}

CameraRules RealRules()
{
    CameraRules rules;
    rules.open = [](const std::wstring& link, Size frame) { return std::make_unique<MediaFoundationCamera>(link, frame); };
    rules.isThere = [](const std::wstring& link) {
        const auto all = AskWindows();
        return !all || std::any_of(all->begin(), all->end(), [&](const Listed& c) { return SameLink(c.link, link); });
    };
    rules.changed = [] {
        std::function<void()> tell;
        {
            std::lock_guard hold(All().lock);
            tell = All().changed;
        }
        if (tell) tell();
    };
    return rules;
}
}

std::vector<std::shared_ptr<Camera>> ListCameras()
{
    std::lock_guard hold(All().listing);
    auto& known = All().known;
    const auto now = AskWindows();
    if (!now) return {};
    std::erase_if(known, [&](const auto& camera) {
        const bool there = std::any_of(now->begin(), now->end(), [&](const Listed& c) { return SameLink(c.link, camera->Link()); });
        if (!there) camera->TakenAway();
        return camera->Gone(); // Its thread keeps it as long as it needs it.
    });
    std::vector<std::shared_ptr<Camera>> cameras;
    for (const auto& listed : *now) {
        if (listed.link.empty() || IsOwnCamera(listed.name)) continue;
        const auto at = std::find_if(known.begin(), known.end(), [&](const auto& camera) { return SameLink(camera->Link(), listed.link); });
        if (at != known.end()) cameras.push_back(*at);
        else cameras.push_back(known.emplace_back(std::make_shared<Camera>(listed.link, listed.name, RealRules())));
    }
    return cameras;
}

void OnCameraChange(std::function<void()> changed)
{
    std::lock_guard hold(All().lock);
    All().changed = std::move(changed);
}

bool CloseCameras(DWORD ms)
{
    std::lock_guard hold(All().listing);
    for (const auto& camera : All().known) camera->Hurry();
    const auto closed = [] {
        return std::none_of(All().known.begin(), All().known.end(), [](const auto& camera) { return camera->Running(); });
    };
    for (const auto end = GetTickCount64() + ms; !closed(); Sleep(10))
        if (GetTickCount64() >= end) return false;
    return true;
}

}
