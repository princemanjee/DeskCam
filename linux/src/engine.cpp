#include "engine.h"

#include "composer.h"
#include "frame_clock.h"

#include <optional>
#include <utility>

namespace deskcam {

namespace {
using Clock = std::chrono::steady_clock;
constexpr std::chrono::milliseconds kIdle{ 100 }; // How soon a wish is seen while the camera waits for an app.
constexpr std::chrono::milliseconds kLate{ 50 };  // When a received picture is shown again, if no other came.
}

Engine::Engine(OpenCamera open, Source source, Size size, std::function<void()> changed)
    : open_(std::move(open)), source_(std::move(source)), changed_(std::move(changed))
{
    wanted_.size = state_.size = size;
    thread_ = std::thread([this] { Run(); });
}

Engine::~Engine()
{
    {
        const std::lock_guard hold(lock_);
        over_ = true;
    }
    news_.notify_all();
    thread_.join();
}

template <class F> void Engine::Change(F how)
{
    bool other;
    {
        const std::lock_guard hold(lock_);
        const State before = state_;
        how();
        other = !(state_ == before);
    }
    news_.notify_all();
    if (other) changed_();
}

void Engine::StartCamera()
{
    Change([this] { wanted_.camera = state_.camera = true, state_.problem.clear(); });
}

void Engine::StopCamera()
{
    Change([this] { wanted_.camera = state_.camera = false, state_.problem.clear(); });
}

void Engine::SetSize(Size size)
{
    Change([&] { wanted_.size = size; });
}

void Engine::SetWindowShown(bool shown)
{
    Change([&] { wanted_.window = shown; });
}

void Engine::SetReceiving(bool receiving)
{
    Change([&] { wanted_.receiving = receiving, received_ = nullptr; });
}

void Engine::Show(std::shared_ptr<const Finished> received)
{
    Change([&] {
        if (wanted_.receiving) received_ = std::move(received);
    });
}

Engine::State Engine::Now() const
{
    const std::lock_guard hold(lock_);
    return state_;
}

std::shared_ptr<const Finished> Engine::Preview() const
{
    const std::lock_guard hold(lock_);
    return preview_;
}

void Engine::Run()
{
    std::unique_ptr<CameraDevice> camera;
    const auto lose = [&](const std::string& why) {
        camera = nullptr;
        Change([&] { wanted_.camera = state_.camera = false, state_.problem = why; });
    };
    bool read = false, resize = false;
    Wanted wanted;
    std::shared_ptr<const Finished> newest; // Of those that were received.

    // What is held while somebody looks.
    struct Live {
        Composer composer;
        Size size;
        std::shared_ptr<const Image> image;
        std::shared_ptr<const Finished> received; // In place of the image.
        std::span<const uint8_t> finished;        // The received one, or of the composer, made of the image.
        bool previewed = false;
    };
    std::optional<Live> live;
    FrameClock clock(Clock::now());

    for (;;) {
        {
            const std::lock_guard hold(lock_);
            if (over_) return;
            resize |= !(wanted.size == wanted_.size);
            wanted = wanted_;
            newest = received_;
        }
        if (!wanted.camera) camera = nullptr;
        if (wanted.camera && !camera) {
            std::string problem;
            camera = open_(wanted.size, problem);
            if (!camera) {
                lose(problem);
                continue;
            }
            resize = true; // An app that still reads can have kept another size.
        }

        const bool before = std::exchange(read, camera && camera->InUse());
        resize |= before && !read;
        if (camera && resize && !read) {
            resize = false; // Once, and again when the next app has gone: it must not flicker if the device refuses.
            std::string ignored;
            if (!(camera->Size() == wanted.size) && !camera->Resize(wanted.size, ignored)) read = camera->InUse();
        }
        const bool needed = read || wanted.window;
        const Size size = camera ? camera->Size() : wanted.size;
        Change([&] {
            state_.read = read;
            state_.needed = needed;
            state_.size = size;
            state_.waits = camera && !(size == wanted.size);
            if (!wanted.window) preview_ = nullptr;
        });

        if (!needed) {
            live.reset();
            if (camera) {
                camera->Wait(kIdle);
            } else {
                std::unique_lock hold(lock_);
                news_.wait(hold, [&] { return over_ || !(wanted_ == wanted); });
            }
            continue;
        }

        const auto image = wanted.receiving ? nullptr : source_();
        const auto received = newest && newest->size == size ? newest : nullptr;
        if (!live || !(live->size == size)) live.emplace(Live{ Composer(size), size, nullptr, nullptr, {}, false });
        const bool other = received != live->received;
        if (live->finished.empty() || image != live->image || other) {
            live->image = image;
            live->received = received;
            live->finished = received ? received->i420 : live->composer.Compose(image ? image->View() : Picture{});
            live->previewed = false;
        }
        if (camera && !camera->Write(live->finished)) {
            lose("The DeskCam camera is gone. Start it again in the menu.");
            continue;
        }
        if (!wanted.window) {
            live->previewed = false;
        } else if (!live->previewed) {
            live->previewed = true;
            auto finished = received ? received
                : std::make_shared<const Finished>(Finished{ { live->finished.begin(), live->finished.end() }, size });
            const std::lock_guard hold(lock_);
            if (wanted_.window) preview_ = std::move(finished);
        }
        // Received pictures come at the pace of the other machine, and each is shown at once.
        const auto next = received && other ? Clock::now() + kLate : clock.Next(Clock::now());
        std::unique_lock hold(lock_);
        news_.wait_until(hold, next, [&] { return over_ || received_ != newest; });
    }
}

}
