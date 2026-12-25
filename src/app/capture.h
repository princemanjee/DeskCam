// Windows.Graphics.Capture in, a scaled picture with black bars out.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <d3d11_1.h>

#include "app/sources.h"
#include "app/title_bar.h"
#include "core/geometry.h"

#include <atomic>

namespace deskcam {

// A GPU device. Each thread that captures has its own.
struct Gpu {
    Gpu();
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrtDevice{ nullptr };
};

// The newest picture of a source, as a texture.
class SourceCapture {
public:
    virtual ~SourceCapture() = default;
    // Moves on to the newest picture. False when it has not changed.
    virtual bool Poll() = 0;
    virtual ID3D11Texture2D* Texture() const = 0; // Null before the first picture.
    virtual Rect Picture() const = 0;             // The part of it to show. Empty: show black.
    virtual void For(Size) {}                     // It is drawn into a frame of another size from now on.
};

// A window or a monitor.
class Capture : public SourceCapture {
public:
    // While hideTitleBar is true, the picture of a window is its content only.
    Capture(const Gpu& gpu, const Source& source, const std::atomic<bool>& hideTitleBar);
    ~Capture() override;
    Capture(const Capture&) = delete;

    bool Poll() override; // To the newest frame and crop.
    ID3D11Texture2D* Texture() const override { return texture_.get(); }
    Rect Picture() const override { return picture_; }

private:
    void StartSession();
    void CloseSession() noexcept;
    bool TakeFrame();
    Rect Crop();
    void RefreshWhenSettled(bool fresh);
    bool IsBlocked() const;

    const Gpu& gpu_;
    bool blocked_ = false; // The window blocks capture now.
    bool hidden_ = false;  // It does, or no frame has come since it did.
    uint64_t cutOffAt_ = 0; // When a resize cut off the newest frame; 0 if it is whole.
    uint64_t changedAt_ = 0; // When the window last changed shape; 0 once a later frame is here.
    bool refreshed_ = false; // A new session was started for that change.
    std::optional<WindowShape> shape_;
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item_{ nullptr };
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool pool_{ nullptr };
    winrt::Windows::Graphics::Capture::GraphicsCaptureSession session_{ nullptr };
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame frame_{ nullptr }; // Held, so its texture is not reused.
    winrt::Windows::Graphics::SizeInt32 poolSize_{};
    winrt::com_ptr<ID3D11Texture2D> texture_;
    Size content_;   // The used top-left part of the texture.
    Size frameSize_; // The whole window in that frame; larger than content_ if cut off.
    Rect picture_;

    const std::atomic<bool>& hideTitleBar_;
    std::optional<WindowMeasure> window_; // Empty for a monitor.
    FrameCropper cropper_;
};

// Scales a part of a texture into a frame of a fixed size with the GPU's video processor.
class Renderer {
public:
    // Format is DXGI_FORMAT_NV12 or DXGI_FORMAT_B8G8R8A8_UNORM.
    Renderer(const Gpu& gpu, Size frame, DXGI_FORMAT format);

    // Calls use(const D3D11_MAPPED_SUBRESOURCE&) with the finished picture. The part is not empty.
    template <class Use>
    void Render(ID3D11Texture2D* source, Rect part, Use&& use)
    {
        Draw(source, part);
        D3D11_MAPPED_SUBRESOURCE map{};
        winrt::check_hresult(gpu_.context->Map(readable_.get(), 0, D3D11_MAP_READ, 0, &map));
        use(map);
        gpu_.context->Unmap(readable_.get(), 0);
    }

    Size Frame() const { return frame_; }

private:
    void Draw(ID3D11Texture2D* source, Rect part);
    void Prepare(Size texture);

    const Gpu& gpu_;
    const Size frame_;
    Size input_;
    winrt::com_ptr<ID3D11VideoDevice> videoDevice_;
    winrt::com_ptr<ID3D11VideoContext1> videoContext_;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> enumerator_;
    winrt::com_ptr<ID3D11VideoProcessor> processor_;
    winrt::com_ptr<ID3D11Texture2D> target_;
    winrt::com_ptr<ID3D11Texture2D> readable_;
    winrt::com_ptr<ID3D11VideoProcessorOutputView> targetView_;
    const bool nv12_;
};

}
