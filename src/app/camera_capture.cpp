#include "app/camera_capture.h"

namespace deskcam {

bool CameraCapture::Poll()
{
    std::shared_ptr<const CameraPicture> picture;
    if (!use_.Next(picture)) return false;
    shown_ = picture != nullptr;
    if (!shown_) return true;
    if (!texture_ || size_ != picture->size) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = picture->size.width;
        d.Height = picture->size.height;
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET; // The video processor takes no texture without a use.
        texture_ = nullptr;
        winrt::check_hresult(gpu_.device->CreateTexture2D(&d, nullptr, texture_.put()));
        size_ = picture->size;
    }
    gpu_.context->UpdateSubresource(texture_.get(), 0, nullptr, picture->bgra.data(), size_.width * 4, 0);
    return true;
}

std::unique_ptr<SourceCapture> StartCapture(const Gpu& gpu, const Source& source, const std::atomic<bool>& hideTitleBar, Size frame)
{
    if (source.camera) return std::make_unique<CameraCapture>(gpu, source.camera, frame);
    return std::make_unique<Capture>(gpu, source, hideTitleBar);
}

}
