// Feeds the camera: while an app reads it, captures the source and publishes frames.
#pragma once
#include "app/sources.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace deskcam {

class Engine {
public:
    // sourceGone is called on the engine's thread when the source is closed or unplugged.
    // hideTitleBar is read for every frame.
    Engine(std::wstring userSid, const std::atomic<bool>& hideTitleBar, std::function<void()> sourceGone);

    void SetSource(std::optional<Source> source);
    std::optional<Source> CurrentSource() const;

private:
    void Run(std::stop_token stop);

    const std::wstring userSid_;
    const std::atomic<bool>& hideTitleBar_;
    const std::function<void()> sourceGone_;
    mutable std::mutex lock_;
    std::optional<Source> source_;
    unsigned version_ = 0; // Raised by every SetSource.
    std::jthread thread_;  // Last: it uses all of the above.
};

}
