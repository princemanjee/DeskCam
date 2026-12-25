// Which picture the camera and the window show, 30 times a second, and whether anybody needs it.
#pragma once
#include "loopback.h"
#include "pw_stream.h"

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace deskcam {

// One finished picture, as the camera has it: tightly packed I420.
struct Finished {
    std::vector<uint8_t> i420;
    Size size;
};

// All but the constructor and destructor may be called from any thread, and none of it waits for the camera.
class Engine {
public:
    // Looks for the camera and opens it. Empty when it fails, and `problem` says why.
    using OpenCamera = std::function<std::unique_ptr<CameraDevice>(Size size, std::string& problem)>;
    // The newest picture of the source, or nothing for black.
    using Source = std::function<std::shared_ptr<const Image>()>;

    struct State {
        bool camera = false; // Call apps have the camera. If not, `problem` says why, unless it was stopped.
        bool read = false;   // An app reads it now.
        bool needed = false; // Somebody looks: an app, or the user at the window. If not, no source is asked.
        bool waits = false;  // The camera gets the size that was chosen when the app stops reading.
        Size size;           // What the picture is made in now.
        std::string problem;
        bool operator==(const State&) const = default;
    };

    // `changed` is called when Now() is another, on the engine's thread or inside of the call that did it. There is no
    // camera until StartCamera.
    Engine(OpenCamera open, Source source, Size size, std::function<void()> changed);

    // Leaves a black picture, and takes the camera away.
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    void StartCamera();
    void StopCamera();
    void SetSize(Size size);
    void SetWindowShown(bool shown);

    // While receiving, Show gives the picture and the source is not asked. It is black until one is there in the size
    // that is made now, and with nothing.
    void SetReceiving(bool receiving);
    void Show(std::shared_ptr<const Finished> received);

    State Now() const;

    // The newest picture for the window. Nothing while it is not shown.
    std::shared_ptr<const Finished> Preview() const;

private:
    struct Wanted {
        bool camera = false, window = false, receiving = false;
        Size size;
        bool operator==(const Wanted&) const = default;
    };

    void Run();
    template <class F> void Change(F how); // Under the lock; then it tells of another state.

    const OpenCamera open_;
    const Source source_;
    const std::function<void()> changed_;
    mutable std::mutex lock_; // For all below.
    std::condition_variable news_;
    Wanted wanted_;
    State state_;
    std::shared_ptr<const Finished> preview_, received_;
    bool over_ = false;
    std::thread thread_; // Last: it uses all of the above.
};

}
