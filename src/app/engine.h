// Feeds the camera: while an app reads it, captures the source, or takes the picture that another
// machine sends, and publishes frames.
#pragma once
#include "app/feed.h"
#include "app/sources.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace deskcam {

class Engine {
public:
    // sourceGone is called with the source, on the engine's thread, when it is closed or unplugged.
    // hideTitleBar is read for every frame.
    Engine(std::wstring userSid, const std::atomic<bool>& hideTitleBar, Feed& feed, std::function<void(const Source&)> sourceGone);

    void SetSource(std::optional<Source> source);
    Chosen Current() const;
    std::optional<Source> CurrentSource() const { return Current().source; }

    // On: the camera shows the feed, black when that has no picture. Off: the source.
    void SetReceiving(bool on) { receiving_ = on; }

private:
    void Run(std::stop_token stop);

    const std::wstring userSid_;
    const std::atomic<bool>& hideTitleBar_;
    Feed& feed_;
    std::atomic<bool> receiving_ = false;
    const std::function<void(const Source&)> sourceGone_;
    mutable std::mutex lock_;
    std::optional<Source> source_;
    unsigned version_ = 0; // Raised by every SetSource.
    std::jthread thread_;  // Last: it uses all of the above.
};

}
