// A PipeWire node that gives pictures as a desktop does: when it is told to, with the place of the window beside
// them. Needs a running PipeWire (linux/tests/session.sh).
#pragma once
#include "composer.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace deskcam {

class MadeUpScreen {
public:
    // Paints one picture: its first byte, and the bytes from one row to the next.
    using Paint = std::function<void(uint8_t* bgra, uint32_t stride)>;
    struct Region {
        int32_t x, y;
        uint32_t width, height;
    };

    // Without `seeThrough` the fourth byte of a pixel has no meaning (BGRx).
    explicit MadeUpScreen(Size size, bool seeThrough = true);
    ~MadeUpScreen(); // As when the window is closed.
    MadeUpScreen(const MadeUpScreen&) = delete;

    uint32_t Node() const;
    uint64_t Serial() const;

    // How often somebody began to take the pictures.
    int Starts() const;

    // Whether somebody takes the pictures now.
    bool Watched() const;

    // One picture. False when nobody took it within 3 seconds.
    bool Show(const Paint& paint, std::optional<Region> window = {});

    // A buffer that says that it holds nothing, or more than it does.
    bool ShowBroken(uint32_t bytes, int32_t stride);

    void Resize(Size size);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
