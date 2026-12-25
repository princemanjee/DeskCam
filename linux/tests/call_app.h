// Reads the camera as a call app does: with buffers from the kernel. Needs the loaded module.
#pragma once
#include "../../tests/check.h"
#include "loopback.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <optional>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

namespace deskcam {

inline std::string Camera(const std::string& name = "DeskCam")
{
    const auto found = FindCamera(name);
    if (found.path.empty()) throw std::runtime_error(found.problem);
    return found.path;
}

struct Seen {
    int y, u, v;       // Of the first pixel,
    bool even;         // and whether all others are the same.
    std::chrono::steady_clock::time_point at;
    bool Black() const { return y == 16 && u == 128 && v == 128 && even; }
};

class Reader {
    using Clock = std::chrono::steady_clock;

public:
    explicit Reader(const std::string& name = "DeskCam")
    {
        fd_ = open(Camera(name).c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        CHECK(fd_ >= 0);
        format_.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        CHECK_EQ(ioctl(fd_, VIDIOC_G_FMT, &format_), 0);
        CHECK_EQ(ioctl(fd_, VIDIOC_S_FMT, &format_), 0);
        v4l2_requestbuffers want{};
        want.count = 4, want.type = V4L2_BUF_TYPE_VIDEO_CAPTURE, want.memory = V4L2_MEMORY_MMAP;
        CHECK_EQ(ioctl(fd_, VIDIOC_REQBUFS, &want), 0);
        for (uint32_t i = 0; i < want.count; ++i) {
            v4l2_buffer b = Buffer(i);
            CHECK_EQ(ioctl(fd_, VIDIOC_QUERYBUF, &b), 0);
            void* at = mmap(nullptr, b.length, PROT_READ, MAP_SHARED, fd_, b.m.offset);
            CHECK(at != MAP_FAILED);
            maps_.push_back({ static_cast<const uint8_t*>(at), b.length });
            CHECK_EQ(ioctl(fd_, VIDIOC_QBUF, &b), 0);
        }
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        CHECK_EQ(ioctl(fd_, VIDIOC_STREAMON, &type), 0);
    }

    ~Reader()
    {
        for (auto& [at, length] : maps_) munmap(const_cast<uint8_t*>(at), length);
        close(fd_);
    }
    Reader(const Reader&) = delete;

    const v4l2_pix_format& Format() const { return format_.fmt.pix; }

    // The next picture, or nothing after 3 seconds. `copy` gets all of it.
    std::optional<Seen> Next(std::vector<uint8_t>* copy = nullptr)
    {
        for (const auto end = Clock::now() + std::chrono::seconds(3); Clock::now() < end;) {
            pollfd p{ fd_, POLLIN, 0 };
            poll(&p, 1, 100);
            v4l2_buffer b = Buffer(0);
            if (ioctl(fd_, VIDIOC_DQBUF, &b)) {
                CHECK_EQ(errno, EAGAIN);
                continue;
            }
            const auto at = Clock::now();
            const uint8_t* p0 = maps_[b.index].first;
            const size_t luma = size_t(Format().width) * Format().height;
            CHECK_EQ(size_t(b.bytesused), luma * 3 / 2);
            const auto even = [&](size_t from, size_t count) { return !memcmp(p0 + from, p0 + from + 1, count - 1); };
            const Seen seen{ p0[0], p0[luma], p0[luma * 5 / 4],
                             even(0, luma) && even(luma, luma / 4) && even(luma * 5 / 4, luma / 4), at };
            if (copy) copy->assign(p0, p0 + luma * 3 / 2);
            CHECK_EQ(ioctl(fd_, VIDIOC_QBUF, &b), 0);
            return seen;
        }
        return {};
    }

    // Reads on until a picture that is not black.
    void UntilLive()
    {
        for (int i = 0; i < 30; ++i)
            if (const auto seen = Next(); seen && !seen->Black()) return;
        throw std::runtime_error("the picture stays black");
    }

    // Reads on until black, and gives the time from `since`. Before that, only whole pictures of the writer: never
    // the green that zeros are.
    std::chrono::milliseconds UntilBlack(Clock::time_point since)
    {
        while (const auto seen = Next()) {
            if (seen->Black()) return std::chrono::duration_cast<std::chrono::milliseconds>(seen->at - since);
            CHECK(seen->even && seen->u == 128 && seen->v == 128);
        }
        throw std::runtime_error("no black picture");
    }

private:
    static v4l2_buffer Buffer(uint32_t index)
    {
        v4l2_buffer b{};
        b.index = index, b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE, b.memory = V4L2_MEMORY_MMAP;
        return b;
    }

    int fd_ = -1;
    v4l2_format format_{};
    std::vector<std::pair<const uint8_t*, size_t>> maps_;
};

}
