#include "loopback.h"

#include "composer.h"
#include "core/camera_format.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <linux/videodev2.h>
#include <optional>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace deskcam {

namespace {
// The module's own event: its first 32 bits are 1 while an app reads, else 0.
constexpr uint32_t kUsageEvent = V4L2_EVENT_PRIVATE_START + 0x08E00001;
constexpr int kCrashMs = 1000;

constexpr const char* kNotInstalled = "The DeskCam camera is not installed. Run "
                                      "sudo apt install linux-main-modules-v4l2loopback-$(uname -r), then restart.";
constexpr const char* kTaken = "Another program uses the DeskCam camera.";

int Ask(int fd, unsigned long what, void* with)
{
    int r;
    do r = ioctl(fd, what, with);
    while (r < 0 && errno == EINTR);
    return r;
}

int OpenDevice(const std::string& path)
{
    return open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
}

std::string Why(const std::string& what)
{
    return what + ": " + std::strerror(errno);
}

template <size_t N> std::string Text(const __u8 (&from)[N])
{
    const char* p = reinterpret_cast<const char*>(from);
    return { p, strnlen(p, N) };
}

// The size that the camera then has: while an app still reads it, that of before. Empty when it fails.
Size SetFormat(int fd, Size size)
{
    v4l2_format f{};
    f.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    f.fmt.pix.width = size.width;
    f.fmt.pix.height = size.height;
    f.fmt.pix.pixelformat = V4L2_PIX_FMT_YUV420;
    f.fmt.pix.field = V4L2_FIELD_NONE;
    f.fmt.pix.colorspace = V4L2_COLORSPACE_REC709;
    if (Ask(fd, VIDIOC_S_FMT, &f)) return {};
    if (f.fmt.pix.pixelformat == V4L2_PIX_FMT_YUV420) return { f.fmt.pix.width, f.fmt.pix.height };
    errno = EBUSY; // An app still reads what another program wrote.
    return {};
}

// Controls have names. Their numbers belong to the version of the module.
bool SetControl(int fd, const char* name, int value)
{
    v4l2_queryctrl q{};
    for (q.id = V4L2_CTRL_FLAG_NEXT_CTRL; !Ask(fd, VIDIOC_QUERYCTRL, &q); q.id |= V4L2_CTRL_FLAG_NEXT_CTRL)
        if (Text(q.name) == name) {
            v4l2_control c{ q.id, value };
            return !Ask(fd, VIDIOC_S_CTRL, &c);
        }
    errno = ENOTSUP;
    return false;
}

// Gives the module the picture that it shows when nothing was written for a while. Without one it shows zeros,
// which are green. It takes the picture only from the device's next opener, and only in a buffer of its own.
bool SetCrashPicture(int device, const std::string& path, Size size)
{
    if (!SetControl(device, "timeout_image_io", 1)) return false;
    const int fd = OpenDevice(path);
    if (fd < 0) return false;

    bool done = false;
    v4l2_requestbuffers want{};
    want.count = 1, want.type = V4L2_BUF_TYPE_VIDEO_OUTPUT, want.memory = V4L2_MEMORY_MMAP;
    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_OUTPUT, buffer.memory = V4L2_MEMORY_MMAP;
    if (SetFormat(fd, size) == size && !Ask(fd, VIDIOC_REQBUFS, &want) && !Ask(fd, VIDIOC_QUERYBUF, &buffer)) {
        const auto black = BlackI420(size);
        void* at = buffer.length < black.size()
            ? MAP_FAILED
            : mmap(nullptr, buffer.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, buffer.m.offset);
        if (at != MAP_FAILED) {
            std::copy(black.begin(), black.end(), static_cast<uint8_t*>(at));
            buffer.bytesused = uint32_t(black.size());
            done = !Ask(fd, VIDIOC_QBUF, &buffer);
            munmap(at, buffer.length);
        }
    }
    const int error = errno;
    close(fd);
    errno = error;
    return done && SetControl(device, "timeout", kCrashMs);
}
}

// The name of a camera of the module. Nothing when the device is another one, or none.
static std::optional<std::string> NameOfOutput(const std::string& path)
{
    const int fd = OpenDevice(path);
    if (fd < 0) return {};
    v4l2_capability can{};
    const bool loopback = !Ask(fd, VIDIOC_QUERYCAP, &can) && Text(can.driver) == "v4l2 loopback";
    close(fd);
    return loopback ? std::optional(Text(can.card)) : std::nullopt;
}

bool IsOwnDevice(const std::string& path)
{
    const auto name = NameOfOutput(path);
    return name && IsOwnCamera(std::wstring(name->begin(), name->end()));
}

FoundCamera FindCamera(const std::string& name, const std::string& folder)
{
    bool other = false;
    std::error_code ignored;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ignored)) {
        const std::string path = entry.path();
        if (!entry.path().filename().string().starts_with("video") || !entry.is_character_file(ignored)) continue;
        const auto found = NameOfOutput(path);
        if (found == name) return { path, {} };
        other |= found.has_value();
    }
    if (other) return { {}, "Another program uses the camera module of this computer, so there is no DeskCam camera." };
    return { {}, kNotInstalled };
}

std::unique_ptr<Loopback> Loopback::Open(const std::string& path, deskcam::Size size, std::string& problem)
{
    std::unique_ptr<Loopback> camera(new Loopback);
    camera->path_ = path;
    if (!camera->Start(size, problem)) return nullptr;
    return camera;
}

Loopback::~Loopback() { Stop(); }

bool Loopback::Start(deskcam::Size size, std::string& problem)
{
    const auto fail = [&](const std::string& why) {
        problem = why;
        if (device_ >= 0) close(device_);
        device_ = -1;
        return false;
    };

    device_ = OpenDevice(path_);
    if (device_ < 0) return fail(Why("The DeskCam camera cannot be opened"));

    size = SetFormat(device_, size);
    // While another program writes to it, the device says that it is no output at all.
    if (!size.width) return fail(errno == EBUSY || errno == EINVAL ? kTaken : Why("The DeskCam camera does not work"));

    v4l2_streamparm rate{};
    rate.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    rate.parm.output.timeperframe = { 1, 30 };
    if (Ask(device_, VIDIOC_S_PARM, &rate)) return fail(Why("The DeskCam camera does not take 30 pictures a second"));

    // From the first picture on, call apps see a camera.
    if (!WriteAll(BlackI420(size))) return fail(errno == EBUSY ? kTaken : Why("The DeskCam camera takes no picture"));
    if (!SetCrashPicture(device_, path_, size)) return fail(Why("The DeskCam camera cannot be set up"));

    v4l2_event_subscription usage{};
    usage.type = kUsageEvent;
    usage.flags = V4L2_EVENT_SUB_FL_SEND_INITIAL;
    if (Ask(device_, VIDIOC_SUBSCRIBE_EVENT, &usage)) return fail(Why("The DeskCam camera does not say who reads it"));

    size_ = size;
    inUse_ = false;
    InUse();
    return true;
}

void Loopback::Stop()
{
    if (device_ < 0) return;
    WriteAll(BlackI420(size_));
    close(device_);
    device_ = -1;
}

bool Loopback::InUse()
{
    v4l2_event event{};
    while (device_ >= 0 && !Ask(device_, VIDIOC_DQEVENT, &event)) {
        if (event.type != kUsageEvent) continue;
        uint32_t readers = 0;
        std::memcpy(&readers, event.u.data, sizeof readers);
        inUse_ = readers != 0;
    }
    return inUse_;
}

bool Loopback::Wait(std::chrono::milliseconds time)
{
    const auto end = std::chrono::steady_clock::now() + time;
    const bool before = inUse_;
    while (InUse() == before) {
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(end - std::chrono::steady_clock::now());
        if (left.count() <= 0) break;
        pollfd p{ device_, POLLPRI, 0 };
        poll(&p, 1, int(left.count()));
        if (p.revents & (POLLERR | POLLNVAL) && !(p.revents & POLLPRI)) break; // Gone: the next Write says so.
    }
    return inUse_;
}

bool Loopback::Write(std::span<const uint8_t> i420)
{
    if (device_ < 0) return false;
    return !InUse() || WriteAll(i420);
}

bool Loopback::WriteAll(std::span<const uint8_t> i420)
{
    // The module takes a picture in one piece.
    ssize_t r;
    do r = write(device_, i420.data(), i420.size());
    while (r < 0 && errno == EINTR);
    return r == ssize_t(i420.size());
}

bool Loopback::Resize(deskcam::Size size, std::string& problem)
{
    if (size == size_ && device_ >= 0) return true;
    if (InUse()) {
        problem = "The size changes when the app stops using the camera.";
        return false;
    }
    const deskcam::Size before = size_;
    Stop();
    if (!Start(size, problem)) {
        std::string ignored;
        Start(before, ignored);
        return false;
    }
    if (size_ == size) return true;
    problem = "The size changes when the app stops using the camera."; // One began to read just now.
    return false;
}

}
