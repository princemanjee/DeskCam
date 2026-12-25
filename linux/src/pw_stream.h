// The pictures of one PipeWire node: the window or monitor that the user picked.
#pragma once
#include "composer.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace deskcam {

// A picture of its own, without what is around the window. It never changes.
struct Image {
    std::vector<uint8_t> bgra;
    Size size;
    Picture View() const { return { bgra.data(), size.width * 4, size }; }
};

class PwStream {
public:
    struct Target {
        int remote = -1;                // An open connection to PipeWire, which is then ours. -1: the user's own.
        uint32_t node = 0;
        std::optional<uint64_t> serial; // Better than the number of the node, which can be given out again.
    };

    // Both are called on PipeWire's thread, where this must not be deleted.
    struct Events {
        std::function<void()> first; // The first picture is there.
        std::function<void()> ended; // There will be no more, and none is shown. At most once.
    };

    // Asks for pictures at once. Empty when it fails, and `problem` says why.
    static std::unique_ptr<PwStream> Open(const Target& target, Events events, std::string& problem);

    // No event comes after this.
    ~PwStream();
    PwStream(const PwStream&) = delete;
    PwStream& operator=(const PwStream&) = delete;

    // While nobody needs the pictures, the desktop makes none. The last one stays.
    void SetActive(bool active);

    // The newest picture, or nothing before the first and after the end. A still window sends no new ones. From any
    // thread.
    std::shared_ptr<const Image> Newest() const;

private:
    struct Impl;
    explicit PwStream(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}
