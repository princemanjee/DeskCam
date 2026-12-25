#include "app/live_picture.h" // First: winsock2.h must come before windows.h.

#include "app/engine.h"
#include "core/camera_ids.h"
#include "core/feed_protocol.h"
#include "core/frame_channel.h"

#include <utility>
#include <vector>

namespace deskcam {

namespace {
constexpr DWORD kIdleMs = 100;        // How often to look for an app that opened the camera.
constexpr DWORD kRetryMs = 500;       // Pause after a capture or GPU error.

// What is held while an app is reading the camera.
struct Live {
    std::unique_ptr<FrameWriter> writer;
    LivePicture picture; // Of the source.
    bool receiving = false;
    std::optional<unsigned> feedVersion; // Of the last picture taken from the feed.
};

void PublishBlack(FrameWriter& writer, Size size)
{
    const auto black = BlackNv12(size);
    writer.Publish(size, black.data(), size.width, black.data() + size_t(size.width) * size.height, size.width);
}

void Tick(Live& live, const Chosen& chosen, const std::atomic<bool>& hideTitleBar)
{
    auto& writer = *live.writer;
    const auto wanted = writer.Wanted();
    if (!wanted) return;
    live.picture.Next(*wanted, chosen, hideTitleBar, writer.TakeRefresh(),
        [&](const Planes& p) { writer.Publish(*wanted, p.y, p.pitch, p.uv, p.pitch); });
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

Engine::Engine(std::wstring userSid, const std::atomic<bool>& hideTitleBar, Feed& feed, std::function<void(const Source&)> sourceGone)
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

Chosen Engine::Current() const
{
    std::lock_guard hold(lock_);
    return { source_, version_ };
}

void Engine::Run(std::stop_token stop)
{
    winrt::init_apartment();
    winrt::handle timer{ CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS) };
    Live live;

    while (!stop.stop_requested()) {
        Chosen chosen;
        std::optional<Source> gone;
        {
            std::lock_guard hold(lock_);
            if (source_ && !Exists(*source_)) {
                gone = std::exchange(source_, std::nullopt);
                ++version_;
            }
            chosen = { source_, version_ };
        }
        if (gone) sourceGone_(*gone);

        if (!live.writer) {
            live.writer = FrameWriter::Open(userSid_);
            live.picture = {}; // Capture starts afresh.
        }
        if (live.writer && !live.writer->ReaderAlive()) live = {}; // No one is watching: release everything.
        const bool receiving = receiving_;
        if (live.receiving != receiving) { // Keep only the writer; the other picture starts afresh.
            auto writer = std::move(live.writer);
            live = {};
            live.writer = std::move(writer);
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
            else Tick(live, chosen, hideTitleBar_);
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
