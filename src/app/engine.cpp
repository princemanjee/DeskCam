#include "app/engine.h"

#include "app/capture.h"
#include "core/camera_ids.h"
#include "core/feed_protocol.h"
#include "core/frame_channel.h"

#include <vector>

namespace deskcam {

namespace {
constexpr DWORD kIdleMs = 100;        // How often to look for an app that opened the camera.
constexpr DWORD kRetryMs = 500;       // Pause after a capture or GPU error.
constexpr uint64_t kFirstFrameMs = 400; // After this the old source is blanked.

// What is held while an app is reading the camera.
struct Live {
    std::unique_ptr<FrameWriter> writer;
    std::unique_ptr<Gpu> gpu;
    std::unique_ptr<Capture> capture;
    std::unique_ptr<Renderer> renderer;
    unsigned version = 0;
    uint64_t blankAt = 0; // When to go black if the new source has shown nothing.
    bool receiving = false;
    std::optional<unsigned> feedVersion; // Of the last picture taken from the feed.
};

void PublishBlack(FrameWriter& writer, Size size)
{
    const size_t luma = size_t(size.width) * size.height;
    std::vector<uint8_t> black(Nv12Bytes(size), 128);
    std::fill_n(black.begin(), luma, uint8_t(16));
    writer.Publish(size, black.data(), size.width, black.data() + luma, size.width);
}

void Tick(Live& live, const std::optional<Source>& source, unsigned version, const std::atomic<bool>& hideTitleBar)
{
    auto& writer = *live.writer;
    const auto wanted = writer.Wanted();
    if (!wanted) return;

    bool draw = writer.TakeRefresh();
    if (!live.gpu) live.gpu = std::make_unique<Gpu>();
    if (!live.renderer || live.renderer->Frame() != *wanted) {
        live.renderer = std::make_unique<Renderer>(*live.gpu, *wanted, DXGI_FORMAT_NV12);
        draw = true;
    }
    if (live.version != version) {
        live.capture = nullptr;
        if (source) live.capture = std::make_unique<Capture>(*live.gpu, *source, hideTitleBar);
        live.version = version;
        // Never leave the last source on air when the new one is minimised and draws nothing.
        live.blankAt = GetTickCount64() + (source ? kFirstFrameMs : 0);
    }

    if (live.capture && live.capture->Poll()) {
        draw = true;
        live.blankAt = 0;
    }
    if (live.capture && live.capture->Texture()) {
        if (draw && !live.capture->Picture().width)
            PublishBlack(writer, *wanted);
        else if (draw)
            live.renderer->Render(live.capture->Texture(), live.capture->Picture(), [&](const D3D11_MAPPED_SUBRESOURCE& map) {
                auto y = static_cast<const uint8_t*>(map.pData);
                writer.Publish(*wanted, y, map.RowPitch, y + size_t(map.RowPitch) * wanted->height, map.RowPitch);
            });
    } else if (live.blankAt && GetTickCount64() >= live.blankAt) {
        PublishBlack(writer, *wanted);
        live.blankAt = 0;
    } else if (draw && !live.blankAt) {
        PublishBlack(writer, *wanted);
    }
    writer.Beat();
}

void TickFeed(Live& live, Feed& feed)
{
    auto& writer = *live.writer;
    const auto wanted = writer.Wanted();
    if (!wanted) return;
    if (IsFeedSize(*wanted)) feed.InUse(*wanted);

    const bool refresh = writer.TakeRefresh();
    const unsigned version = feed.Version(); // Read first: a picture that comes now is shown next time again.
    if (refresh || live.feedVersion != version) {
        live.feedVersion = version;
        const bool shown = feed.Picture(*wanted, [&](const uint8_t* nv12) {
            writer.Publish(*wanted, nv12, wanted->width, nv12 + size_t(wanted->width) * wanted->height, wanted->width);
        });
        if (!shown) PublishBlack(writer, *wanted);
    }
    writer.Beat();
}
}

Engine::Engine(std::wstring userSid, const std::atomic<bool>& hideTitleBar, Feed& feed, std::function<void()> sourceGone)
    : userSid_(std::move(userSid)), hideTitleBar_(hideTitleBar), feed_(feed), sourceGone_(std::move(sourceGone)),
      thread_([this](std::stop_token stop) { Run(stop); })
{
}

void Engine::SetSource(std::optional<Source> source)
{
    std::lock_guard hold(lock_);
    source_ = std::move(source);
    ++version_;
}

std::optional<Source> Engine::CurrentSource() const
{
    std::lock_guard hold(lock_);
    return source_;
}

void Engine::Run(std::stop_token stop)
{
    winrt::init_apartment();
    winrt::handle timer{ CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS) };
    Live live;

    while (!stop.stop_requested()) {
        std::optional<Source> source;
        unsigned version;
        bool gone = false;
        {
            std::lock_guard hold(lock_);
            if (source_ && !Exists(*source_)) {
                source_.reset();
                ++version_;
                gone = true;
            }
            source = source_;
            version = version_;
        }
        if (gone) sourceGone_();

        if (!live.writer) {
            live.writer = FrameWriter::Open(userSid_);
            live.version = version - 1; // Capture starts afresh.
        }
        if (live.writer && !live.writer->ReaderAlive()) live = {}; // No one is watching: release everything.
        const bool receiving = receiving_;
        if (live.receiving != receiving) { // Keep only the writer; the other picture starts afresh.
            auto writer = std::move(live.writer);
            live = {};
            live.writer = std::move(writer);
            live.version = version - 1;
            live.receiving = receiving;
        }
        if (!live.writer || !receiving) feed_.NotInUse();
        if (!live.writer) {
            Sleep(kIdleMs);
            continue;
        }

        LARGE_INTEGER due;
        due.QuadPart = -(10'000'000 / LONGLONG(kFramesPerSecond));
        SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE);
        try {
            if (receiving) TickFeed(live, feed_);
            else Tick(live, source, version, hideTitleBar_);
        } catch (...) {
            // The GPU was reset, or the source cannot be captured now. Start over.
            OutputDebugStringW((L"DeskCam: " + std::wstring(winrt::to_message()) + L"\n").c_str());
            live = {};
            Sleep(kRetryMs);
            continue;
        }
        // A received picture is shown at once, not at the next tick.
        const HANDLE either[] = { timer.get(), feed_.PictureChanged() };
        WaitForMultipleObjects(receiving ? 2 : 1, either, FALSE, 1000);
    }
    live = {};
}

}
