// The camera that call apps see: a device of the kernel module v4l2loopback. What is written to it, they read.
#pragma once
#include "core/geometry.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace deskcam {

struct FoundCamera {
    std::string path;    // Empty when there is none that can be used,
    std::string problem; // and then what to tell the user.
};

// Looks at what each device says about itself, never at its number.
FoundCamera FindCamera(const std::string& name = "DeskCam", const std::string& folder = "/dev");

// While this exists, call apps list the camera. Use it from one thread.
class Loopback {
public:
    // Shows black until the first Write. If DeskCam ends without a goodbye, the camera turns black after a second.
    // While an app still reads the camera from before, `size` cannot be had, and the old one stays: ask Size().
    // Empty when it fails, and `problem` says why.
    static std::unique_ptr<Loopback> Open(const std::string& path, Size size, std::string& problem);

    // Leaves a black picture for an app that still reads, and takes the camera away from the others.
    ~Loopback();
    Loopback(const Loopback&) = delete;
    Loopback& operator=(const Loopback&) = delete;

    deskcam::Size Size() const { return size_; }

    // Whether an app reads the camera now.
    bool InUse();

    // Returns at once when an app starts or stops reading, else after `time`. The answer is that of InUse.
    bool Wait(std::chrono::milliseconds time);

    // One finished picture (I420, of this size). While no app reads, nothing is written. False: the device failed.
    bool Write(std::span<const uint8_t> i420);

    // False while an app reads, and when it fails. The size is then as before, unless the device is gone: then
    // Write fails.
    bool Resize(deskcam::Size size, std::string& problem);

private:
    Loopback() = default;
    bool Start(deskcam::Size size, std::string& problem);
    void Stop();
    bool WriteAll(std::span<const uint8_t> i420);

    std::string path_;
    deskcam::Size size_;
    int device_ = -1;
    bool inUse_ = false;
};

}
