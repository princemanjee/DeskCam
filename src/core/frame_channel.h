// Shared memory that carries NV12 frames from the app to the camera DLL.
//
// The DLL (FrameReader) creates it, because only a service may create a name that
// is visible across sessions. The app (FrameWriter) opens it. There is one writer.
// Neither side trusts sizes or counters found in the memory.
#pragma once
#include "core/geometry.h"

#include <windows.h>

#include <memory>
#include <optional>
#include <string>

namespace deskcam {

// A side that has been silent for this long is taken to be gone.
constexpr uint64_t kStaleMs = 2000;
constexpr Size kMaxFrame{ 1920, 1080 };

struct ChannelLayout;

class ChannelMemory {
public:
    ChannelMemory() = default;
    ChannelMemory(ChannelMemory&& o) noexcept { swap(o); }
    ChannelMemory& operator=(ChannelMemory&& o) noexcept { swap(o); return *this; }
    ~ChannelMemory();

    static ChannelMemory Create(const std::wstring& userSid);
    static ChannelMemory Open(const std::wstring& userSid);

    explicit operator bool() const { return view_ != nullptr; }
    ChannelLayout* operator->() const { return view_; }

private:
    void swap(ChannelMemory& o) noexcept { std::swap(section_, o.section_); std::swap(view_, o.view_); }
    static ChannelMemory Map(HANDLE section);

    HANDLE section_ = nullptr;
    ChannelLayout* view_ = nullptr;
};

class FrameReader {
public:
    // Null when the SID is not a SID or the size is not a usable NV12 size.
    static std::unique_ptr<FrameReader> Create(const std::wstring& userSid, Size size);

    // Copies the newest frame, tightly packed. False when there is no picture to show.
    bool Read(uint8_t* nv12, uint64_t now = GetTickCount64());

private:
    ChannelMemory memory_;
    Size size_;
    uint64_t first_ = 0; // Frames up to this one belong to an earlier reader.
};

class FrameWriter {
public:
    // Null when no camera is streaming.
    static std::unique_ptr<FrameWriter> Open(const std::wstring& userSid);

    std::optional<Size> Wanted() const;
    bool ReaderAlive(uint64_t now = GetTickCount64()) const;

    // True once for every new reader: it needs a frame even if the picture did not change.
    bool TakeRefresh();

    void Publish(Size size, const uint8_t* y, uint32_t yPitch, const uint8_t* uv, uint32_t uvPitch);
    void Beat(uint64_t now = GetTickCount64());

private:
    ChannelMemory memory_;
    uint32_t refreshSeen_ = 0;
};

bool IsUsableFrameSize(Size size);

}
