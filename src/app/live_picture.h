// The picture of the chosen source in a wanted size, for the camera and for another machine. Each of the two has
// its own, so that one can rest while the other works.
#pragma once
#include "app/capture.h"
#include "app/feed_sender.h"
#include "app/sources.h"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace deskcam {

// NV12 in the memory of somebody else.
struct Planes {
    const uint8_t* y = nullptr;
    const uint8_t* uv = nullptr;
    uint32_t pitch = 0; // Of both.
};

class LivePicture {
public:
    // Calls show(planes) with a new picture, or show(black) when there is none to show, at most once. Without a
    // call the last one stays. again: also when nothing changed. Throws when the GPU or the capture fails.
    void Next(Size size, const Chosen& chosen, const std::atomic<bool>& hideTitleBar, bool again, const std::function<void(const Planes&)>& show);

private:
    void ShowBlack(Size size, const std::function<void(const Planes&)>& show);

    std::unique_ptr<Gpu> gpu_; // First: the others use it to their end.
    std::unique_ptr<SourceCapture> capture_;
    std::unique_ptr<Renderer> renderer_;
    std::optional<unsigned> version_;
    uint64_t blankAt_ = 0; // When to go black if the new source has shown nothing.
    std::vector<uint8_t> black_;
};

// What this PC sends: its own source, never a picture that it receives, or two machines could send one around.
class SourcePictures : public Pictures {
public:
    // `chosen` is called on the sender's thread; both must live as long as this.
    SourcePictures(std::function<Chosen()> chosen, const std::atomic<bool>& hideTitleBar)
        : chosen_(std::move(chosen)), hideTitleBar_(hideTitleBar) {}

    bool Next(Size size, std::vector<uint8_t>& nv12) override;
    void Rest() override;

private:
    const std::function<Chosen()> chosen_;
    const std::atomic<bool>& hideTitleBar_;
    std::unique_ptr<LivePicture> live_; // Only while the picture is used.
    uint64_t retryAt_ = 0;
};

}
