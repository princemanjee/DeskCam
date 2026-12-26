// The camera device without the kernel module: the test says when an app reads it, and has what was written.
#pragma once
#include "composer.h"
#include "engine.h"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace deskcam {

class MadeUpCamera {
    // Stays the same while DeskCam opens and closes the camera.
    struct Kernel {
        std::mutex lock;
        std::condition_variable news;
        bool open = false, read = false, gone = false, installed = true;
        Size size; // Kept while an app reads, as the module does.
        int written = 0, opened = 0;
        std::vector<uint8_t> last;
    };
    template <class F> auto Look(F get) const
    {
        const std::lock_guard hold(kernel_->lock);
        return get(static_cast<const Kernel&>(*kernel_));
    }

public:
    Engine::OpenCamera Opener()
    {
        return [kernel = kernel_](Size size, std::string& problem) -> std::unique_ptr<CameraDevice> {
            const std::lock_guard hold(kernel->lock);
            if (!kernel->installed) {
                problem = "The camera is not installed. Run this, then restart.";
                return nullptr;
            }
            if (!kernel->read) kernel->size = size;
            kernel->open = true, ++kernel->opened;
            return std::make_unique<Device>(kernel);
        };
    }

    // An app starts or stops reading. None can before DeskCam has opened the camera for the first time: until then it has
    // no size, and it would keep that for as long as the app reads.
    void SetRead(bool on)
    {
        Set([on](Kernel& k) {
            if (on && !k.opened) throw std::logic_error("the test reads the camera before DeskCam has opened it");
            k.read = on;
        });
    }
    void SetGone() { Set([](Kernel& k) { k.gone = true; }); }
    void SetInstalled(bool on) { Set([on](Kernel& k) { k.installed = on; }); }

    bool Open() const { return Look([](const Kernel& k) { return k.open; }); }
    int Opened() const { return Look([](const Kernel& k) { return k.opened; }); }
    // How many pictures an app got.
    int Written() const { return Look([](const Kernel& k) { return k.written; }); }
    Size Now() const { return Look([](const Kernel& k) { return k.size; }); }
    // The brightness in the middle of the newest picture that an app got, or -1.
    int Middle() const { return At(50, 50); }
    // The same in the first quarter of the picture, right of its middle.
    int Corner() const { return At(37, 25); }
    // The same in another row, or anywhere: so many percent from the left and down from the top.
    int Row(uint32_t percent) const { return At(50, percent); }
    int At(uint32_t right, uint32_t down) const
    {
        return Look([&](const Kernel& k) {
            const size_t at = size_t(k.size.height * down / 100) * k.size.width + k.size.width * right / 100;
            return at < k.last.size() ? int(k.last[at]) : -1;
        });
    }

private:
    class Device : public CameraDevice {
    public:
        explicit Device(std::shared_ptr<Kernel> kernel) : kernel_(std::move(kernel)) {}
        ~Device() override
        {
            const std::lock_guard hold(kernel_->lock);
            if (kernel_->read) kernel_->last = BlackI420(kernel_->size);
            kernel_->open = false;
        }
        deskcam::Size Size() const override
        {
            const std::lock_guard hold(kernel_->lock);
            return kernel_->size;
        }
        bool InUse() override
        {
            const std::lock_guard hold(kernel_->lock);
            return kernel_->read;
        }
        bool Wait(std::chrono::milliseconds time) override
        {
            std::unique_lock hold(kernel_->lock);
            const bool before = kernel_->read;
            kernel_->news.wait_for(hold, time, [&] { return kernel_->read != before; });
            return kernel_->read;
        }
        bool Write(std::span<const uint8_t> i420) override
        {
            const std::lock_guard hold(kernel_->lock);
            if (kernel_->gone || i420.size() != size_t(kernel_->size.width) * kernel_->size.height * 3 / 2) return false;
            if (!kernel_->read) return true;
            ++kernel_->written;
            kernel_->last.assign(i420.begin(), i420.end());
            return true;
        }
        bool Resize(deskcam::Size size, std::string&) override
        {
            const std::lock_guard hold(kernel_->lock);
            if (kernel_->read || kernel_->gone) return false;
            kernel_->size = size;
            return true;
        }

    private:
        const std::shared_ptr<Kernel> kernel_;
    };

    template <class F> void Set(F how)
    {
        {
            const std::lock_guard hold(kernel_->lock);
            how(*kernel_);
        }
        kernel_->news.notify_all();
    }

    const std::shared_ptr<Kernel> kernel_ = std::make_shared<Kernel>();
};

}
