// Drives the real camera DLL through Media Foundation, inside this process.
// No registration, no camera service and nothing on screen.
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <ks.h>
#include <ksproxy.h>

#include "check.h"
#include "core/camera_ids.h"
#include "core/frame_channel.h"

#include <thread>

using namespace deskcam;
using winrt::check_hresult;
using winrt::com_ptr;

namespace {
HMODULE g_dll;

std::wstring UniqueSid()
{
    static int n = 0;
    return L"S-1-5-21-2-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++n) + L"-1001";
}

com_ptr<IMFActivate> MakeActivate(const std::wstring& sid, Size size)
{
    auto get = reinterpret_cast<decltype(&DllGetClassObject)>(GetProcAddress(g_dll, "DllGetClassObject"));
    com_ptr<IClassFactory> factory;
    check_hresult(get(kSourceClsid, IID_PPV_ARGS(factory.put())));
    com_ptr<IMFActivate> activate;
    check_hresult(factory->CreateInstance(nullptr, IID_PPV_ARGS(activate.put())));
    check_hresult(activate->SetString(kAttrUserSid, sid.c_str()));
    check_hresult(activate->SetUINT64(kAttrFrameSize, uint64_t(size.width) << 32 | size.height));
    return activate;
}

struct Camera {
    com_ptr<IMFMediaSource> source;
    com_ptr<IMFSourceReader> reader;

    Camera(const std::wstring& sid, Size size)
    {
        check_hresult(MakeActivate(sid, size)->ActivateObject(IID_PPV_ARGS(source.put())));
        check_hresult(MFCreateSourceReaderFromMediaSource(source.get(), nullptr, reader.put()));
    }
    ~Camera() { reader = nullptr; source->Shutdown(); }

    std::vector<uint8_t> Read()
    {
        for (;;) {
            DWORD flags = 0;
            com_ptr<IMFSample> sample;
            check_hresult(reader->ReadSample(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, nullptr, sample.put()));
            CHECK_EQ(int(flags & MF_SOURCE_READERF_ERROR), 0);
            if (!sample) continue;
            com_ptr<IMFMediaBuffer> buffer;
            check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
            BYTE* data;
            DWORD length;
            check_hresult(buffer->Lock(&data, nullptr, &length));
            std::vector<uint8_t> copy(data, data + length);
            buffer->Unlock();
            return copy;
        }
    }
};

bool IsBlack(const std::vector<uint8_t>& f, Size s)
{
    const size_t luma = size_t(s.width) * s.height;
    for (size_t i = 0; i < f.size(); ++i)
        if (f[i] != (i < luma ? 16 : 128)) return false;
    return true;
}
}

TEST(camera_offers_nv12_at_the_chosen_size)
{
    for (Size size : { Size{ 1280, 720 }, Size{ 1920, 1080 } }) {
        Camera cam(UniqueSid(), size);
        com_ptr<IMFMediaType> type;
        check_hresult(cam.reader->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, type.put()));
        GUID subtype;
        UINT32 w, h, num, den;
        check_hresult(type->GetGUID(MF_MT_SUBTYPE, &subtype));
        check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &w, &h));
        check_hresult(MFGetAttributeRatio(type.get(), MF_MT_FRAME_RATE, &num, &den));
        CHECK(subtype == MFVideoFormat_NV12);
        CHECK_EQ(w, size.width);
        CHECK_EQ(h, size.height);
        CHECK_EQ(num / den, 30u);
        type = nullptr;
        CHECK_EQ(cam.reader->GetNativeMediaType(DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 1, type.put()), MF_E_NO_MORE_TYPES);
    }
}

TEST(camera_is_black_without_the_app)
{
    const Size size{ 1280, 720 };
    Camera cam(UniqueSid(), size);
    auto f = cam.Read();
    CHECK_EQ(f.size(), size_t(Nv12Bytes(size)));
    CHECK(IsBlack(f, size));
}

TEST(camera_shows_what_the_app_publishes)
{
    const Size size{ 1280, 720 };
    auto sid = UniqueSid();
    Camera cam(sid, size);
    cam.Read();
    auto writer = FrameWriter::Open(sid);
    CHECK(writer);
    CHECK(writer->Wanted() == size);
    std::vector<uint8_t> picture(Nv12Bytes(size));
    for (size_t i = 0; i < picture.size(); ++i) picture[i] = uint8_t(i * 7);
    writer->Publish(size, picture.data(), size.width, picture.data() + size.width * size.height, size.width);
    cam.Read(); // The reader keeps one sample in flight.
    CHECK(cam.Read() == picture);
}

TEST(camera_runs_at_30_fps)
{
    Camera cam(UniqueSid(), { 1280, 720 });
    cam.Read();
    CHECK(check::OneOfThree([&] {
        LARGE_INTEGER f, a, b;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        for (int i = 0; i < 60; ++i) cam.Read();
        QueryPerformanceCounter(&b);
        const double fps = 60.0 * double(f.QuadPart) / double(b.QuadPart - a.QuadPart);
        std::printf("      %.1f fps\n", fps);
        return fps > 28 && fps < 32;
    }));
}

TEST(camera_can_stop_and_start_again)
{
    const auto sid = UniqueSid();
    com_ptr<IMFMediaSource> source;
    check_hresult(MakeActivate(sid, { 1280, 720 })->ActivateObject(IID_PPV_ARGS(source.put())));
    com_ptr<IMFPresentationDescriptor> pd;
    check_hresult(source->CreatePresentationDescriptor(pd.put()));
    PROPVARIANT start{};
    auto next = [&](MediaEventType want) {
        com_ptr<IMFMediaEvent> e;
        check_hresult(source->GetEvent(0, e.put()));
        MediaEventType type;
        check_hresult(e->GetType(&type));
        CHECK_EQ(type, DWORD(want));
        return e;
    };
    for (int round = 0; round < 3; ++round) {
        check_hresult(source->Start(pd.get(), nullptr, &start));
        next(round ? MEUpdatedStream : MENewStream);
        next(MESourceStarted);
        check_hresult(source->Stop());
        next(MESourceStopped);
    }
    check_hresult(source->Shutdown());
    CHECK_EQ(source->Stop(), MF_E_SHUTDOWN);
}

TEST(camera_refuses_bad_settings)
{
    com_ptr<IMFMediaSource> source;
    CHECK(FAILED(MakeActivate(UniqueSid(), { 9999, 9999 })->ActivateObject(IID_PPV_ARGS(source.put()))));
}

TEST(dll_can_unload_when_all_is_released)
{
    auto can = reinterpret_cast<HRESULT(WINAPI*)()>(GetProcAddress(g_dll, "DllCanUnloadNow"));
    // Media Foundation lets go of the last references on its own threads.
    for (int i = 0; i < 40 && can() != S_OK; ++i) Sleep(50);
    CHECK_EQ(can(), S_OK);
}

int main()
{
    winrt::init_apartment();
    check_hresult(MFStartup(MF_VERSION));
    g_dll = LoadLibraryW(L"deskcam_source.dll");
    if (!g_dll) {
        std::printf("cannot load deskcam_source.dll: %lu\n", GetLastError());
        return 1;
    }
    const int result = check::RunAll();
    MFShutdown();
    return result;
}
