// What the receiver and the engine share: the newest received picture on its way to the camera,
// and, the other way, whether an app uses the camera and in which size.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>

#include "core/geometry.h"

#include <algorithm>
#include <mutex>
#include <vector>

namespace deskcam {

inline std::vector<uint8_t> BlackNv12(Size size)
{
    std::vector<uint8_t> black(Nv12Bytes(size), 128);
    std::fill_n(black.begin(), size_t(size.width) * size.height, uint8_t(16));
    return black;
}

struct CameraUse {
    Size size{ 1280, 720 };
    bool inUse = false;
    bool operator==(const CameraUse&) const = default;
};

class Feed {
public:
    // The receiver's side.
    CameraUse Camera() const
    {
        std::lock_guard hold(lock_);
        return camera_;
    }
    HANDLE CameraChanged() const { return cameraChanged_.get(); } // Set at every change; resets itself.
    // Takes the picture and leaves the memory of an older one in its place.
    void Show(Size size, std::vector<uint8_t>& nv12)
    {
        {
            std::lock_guard hold(lock_);
            picture_.swap(nv12);
            pictureSize_ = size;
            ++version_;
        }
        SetEvent(pictureChanged_.get());
    }
    void Black()
    {
        {
            std::lock_guard hold(lock_);
            pictureSize_ = {};
            ++version_;
        }
        SetEvent(pictureChanged_.get());
    }

    // The engine's side.
    void InUse(Size size) { SetCamera({ size, true }); }
    void NotInUse() { SetCamera({ {}, false }); }
    HANDLE PictureChanged() const { return pictureChanged_.get(); } // Resets itself.
    unsigned Version() const // Another number for every Show and Black.
    {
        std::lock_guard hold(lock_);
        return version_;
    }
    // Calls use(nv12) when there is a picture in this size. False: show black.
    template <class Use>
    bool Picture(Size size, Use&& use) const
    {
        std::lock_guard hold(lock_);
        if (pictureSize_ != size || picture_.size() != Nv12Bytes(size)) return false;
        use(picture_.data());
        return true;
    }

    // The app's side: the size to announce while nobody uses the camera.
    void SetIdleSize(Size size)
    {
        {
            std::lock_guard hold(lock_);
            idleSize_ = size;
            if (!camera_.inUse) camera_.size = size;
        }
        SetEvent(cameraChanged_.get());
    }

private:
    void SetCamera(CameraUse use)
    {
        {
            std::lock_guard hold(lock_);
            if (!use.inUse) use.size = idleSize_;
            if (use == camera_) return;
            camera_ = use;
        }
        SetEvent(cameraChanged_.get());
    }
    static HANDLE NewEvent() { return winrt::check_pointer(CreateEventW(nullptr, FALSE, FALSE, nullptr)); }

    mutable std::mutex lock_;
    CameraUse camera_;
    Size idleSize_{ 1280, 720 };
    std::vector<uint8_t> picture_;
    Size pictureSize_; // Empty: black.
    unsigned version_ = 0;
    const winrt::handle cameraChanged_{ NewEvent() }, pictureChanged_{ NewEvent() };
};

}
