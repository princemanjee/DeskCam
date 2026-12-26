// An installed camera as the system has it: a device of the kernel's own test driver (vivid), which PipeWire takes for a
// webcam. It shows one colour. Only for the virtual machine of `bun run linux:e2e`: plugging needs an administrator.
#pragma once
#include "../../tests/check.h"

#include <chrono>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>

namespace deskcam {

class Webcam {
public:
    static constexpr const char* kName = "vivid (V4L2)"; // In PipeWire.

    Webcam() { Plug(); }
    ~Webcam()
    {
        if (Path().empty()) Set("bind");
    }
    Webcam(const Webcam&) = delete;

    void Unplug() { Set("unbind"); }
    // Returns when it is there and the user may open it.
    void Plug()
    {
        if (Path().empty()) Set("bind");
        for (int i = 0; i < 600; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(50)))
            if (!Path().empty() && !access(Path().c_str(), R_OK | W_OK)) return;
        throw std::runtime_error("the camera of the kernel does not come");
    }

    // One of the driver's pictures, by its name, without the text in it.
    void Show(const std::string& pattern) const
    {
        const int fd = Open();
        const bool done = Choose(fd, "OSD Text Mode", "None") && Choose(fd, "Test Pattern", pattern);
        close(fd);
        if (!done) throw std::runtime_error("the camera of the kernel has no picture " + pattern);
    }

    // Whether another program has it open. PipeWire has it open only while it is on. Asking the device itself would take
    // it from a program that is about to switch it on.
    bool On() const
    {
        const std::string path = Path();
        std::error_code ignored;
        for (const auto& program : std::filesystem::directory_iterator("/proc", ignored)) {
            const std::string id = program.path().filename();
            if (id.find_first_not_of("0123456789") != std::string::npos || id == std::to_string(getpid())) continue;
            for (const auto& file : std::filesystem::directory_iterator(program.path() / "fd", ignored))
                if (std::filesystem::read_symlink(file.path(), ignored) == path) return true;
        }
        return false;
    }

    // The size that it was asked for last.
    std::string Format() const
    {
        const int fd = Open();
        v4l2_format f{};
        f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        ioctl(fd, VIDIOC_G_FMT, &f);
        close(fd);
        return std::to_string(f.fmt.pix.width) + "x" + std::to_string(f.fmt.pix.height);
    }

    int Open() const
    {
        const int fd = open(Path().c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        CHECK(fd >= 0);
        return fd;
    }

private:
    static std::string Path()
    {
        std::error_code ignored;
        for (const auto& entry : std::filesystem::directory_iterator("/sys/class/video4linux", ignored)) {
            std::string name;
            std::getline(std::ifstream(entry.path() / "name"), name);
            if (name.starts_with("vivid")) return "/dev/" + entry.path().filename().string();
        }
        return {};
    }

    static void Set(const std::string& what)
    {
        if (std::system(("echo vivid.0 | sudo tee /sys/bus/platform/drivers/vivid/" + what + " > /dev/null").c_str()))
            throw std::runtime_error(what + " does not work");
    }

    static bool Choose(int fd, const std::string& control, const std::string& value)
    {
        v4l2_queryctrl q{};
        for (q.id = V4L2_CTRL_FLAG_NEXT_CTRL; !ioctl(fd, VIDIOC_QUERYCTRL, &q); q.id |= V4L2_CTRL_FLAG_NEXT_CTRL) {
            if (control != reinterpret_cast<const char*>(q.name)) continue;
            for (int i = q.minimum; i <= q.maximum; ++i) {
                v4l2_querymenu item{};
                item.id = q.id, item.index = uint32_t(i);
                if (ioctl(fd, VIDIOC_QUERYMENU, &item) || value != reinterpret_cast<const char*>(item.name)) continue;
                v4l2_control c{ q.id, i };
                return !ioctl(fd, VIDIOC_S_CTRL, &c);
            }
        }
        return false;
    }
};

}
