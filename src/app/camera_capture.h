#pragma once
#include "app/camera.h"
#include "app/capture.h"

namespace deskcam {

// The picture of a camera as a texture. The camera is on as long as this exists.
class CameraCapture : public SourceCapture {
public:
    CameraCapture(const Gpu& gpu, std::shared_ptr<Camera> camera, Size frame) : gpu_(gpu), use_(std::move(camera), frame) {}

    bool Poll() override;
    ID3D11Texture2D* Texture() const override { return texture_.get(); }
    Rect Picture() const override { return shown_ ? Rect{ 0, 0, size_.width, size_.height } : Rect{}; }
    void For(Size frame) override { use_.For(frame); }

private:
    const Gpu& gpu_;
    CameraUser use_;
    winrt::com_ptr<ID3D11Texture2D> texture_;
    Size size_;
    bool shown_ = false;
};

// Starts to capture a source of any kind, for a frame of this size.
std::unique_ptr<SourceCapture> StartCapture(const Gpu& gpu, const Source& source, const std::atomic<bool>& hideTitleBar, Size frame);

}
