#include "app/capture.h"

#include "core/camera_ids.h"

#include <d3d11_4.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.Metadata.h>

#include <algorithm>
#include <utility>

using winrt::check_hresult;
using winrt::com_ptr;
namespace wgc = winrt::Windows::Graphics::Capture;
namespace wdx = winrt::Windows::Graphics::DirectX;

namespace deskcam {

Gpu::Gpu()
{
    check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
        nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
    // The frame pool uses the device from its own threads.
    device.as<ID3D11Multithread>()->SetMultithreadProtected(TRUE);
    winrt::Windows::Foundation::IInspectable wrapped;
    check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device.as<IDXGIDevice>().get(),
        reinterpret_cast<::IInspectable**>(winrt::put_abi(wrapped))));
    winrtDevice = wrapped.as<wdx::Direct3D11::IDirect3DDevice>();
}

// Capture

namespace {
constexpr auto kPixelFormat = wdx::DirectXPixelFormat::B8G8R8A8UIntNormalized;
constexpr uint64_t kResizeWaitMs = 100;
constexpr uint64_t kSettledMs = 300; // Longer than Windows takes to maximise or restore a window.
constexpr uint64_t kRefreshMs = 400;
constexpr int kDragStep = 64; // A frame cut off by more than this is a corner of the window, not worth showing.
constexpr int kPoolFrames = 3; // One is held for repeats; two keep the capture flowing.
}

Capture::Capture(const Gpu& gpu, const Source& source, const std::atomic<bool>& hideTitleBar)
    : gpu_(gpu), hideTitleBar_(hideTitleBar)
{
    if (source.window) window_.emplace(source.window);
    auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    if (source.window)
        check_hresult(interop->CreateForWindow(source.window, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item_)));
    else
        check_hresult(interop->CreateForMonitor(source.monitor, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item_)));

    poolSize_ = item_.Size();
    poolSize_.Width = std::max(poolSize_.Width, 1);
    poolSize_.Height = std::max(poolSize_.Height, 1);
    StartSession();
}

void Capture::StartSession()
{
    // The last picture stays usable: texture_ keeps it alive without its pool.
    CloseSession();
    pool_ = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(gpu_.winrtDevice, kPixelFormat, kPoolFrames, poolSize_);
    session_ = pool_.CreateCaptureSession(item_);

    using winrt::Windows::Foundation::Metadata::ApiInformation;
    const auto type = winrt::name_of<wgc::GraphicsCaptureSession>();
    // No yellow frame around the source: it would be seen on the owner's screen all through a call.
    if (ApiInformation::IsPropertyPresent(type, L"IsBorderRequired")) {
        try {
            session_.IsBorderRequired(false);
        } catch (const winrt::hresult_error&) {
            // Windows refused; the frame is only cosmetic.
        }
    }
    session_.StartCapture();
}

Capture::~Capture() { CloseSession(); }

// The frame goes first: it belongs to the pool, and closing it after the pool fails.
void Capture::CloseSession() noexcept
{
    const auto close = [](auto& object) {
        try {
            if (object) object.Close();
        } catch (const winrt::hresult_error&) {
            // The GPU or the source is already gone.
        }
        object = nullptr;
    };
    close(frame_);
    close(session_);
    close(pool_);
}

// Windows blackens a window that blocks capture, or sends no more frames of it. Then the last
// picture, from before the block, would stay on air.
bool Capture::IsBlocked() const
{
    DWORD how = WDA_NONE;
    return window_ && GetWindowDisplayAffinity(window_->Window(), &how) && how != WDA_NONE;
}

bool Capture::Poll()
{
    const bool was = std::exchange(blocked_, IsBlocked());
    if (blocked_) hidden_ = true;
    else if (was) StartSession(); // It starts with a new frame, also when the window is still.
    const bool fresh = TakeFrame();
    if (fresh && !blocked_) hidden_ = false;
    if (!texture_) return false;
    if (window_) {
        const auto now = window_->Now();
        if (now && shape_ && *now != *shape_) {
            changedAt_ = GetTickCount64();
            refreshed_ = false;
        }
        if (now) shape_ = now;
        RefreshWhenSettled(fresh);
    }
    // The crop may change under a still picture: by the menu, or by a frame that came early.
    const Rect before = picture_;
    picture_ = Crop();
    return fresh || picture_ != before;
}

// While a window is maximised or restored, a frame may show it with the frame of one state in
// the size of the other. If the window is still after that, no other frame comes by itself.
void Capture::RefreshWhenSettled(bool fresh)
{
    if (!changedAt_) return;
    const uint64_t since = GetTickCount64() - changedAt_;
    if (fresh && since >= kSettledMs) {
        changedAt_ = 0;
    } else if (since >= kRefreshMs && !refreshed_ && !IsIconic(window_->Window())) {
        refreshed_ = true;
        StartSession();
    }
}

Rect Capture::Crop()
{
    if (hidden_) return {};
    Rect r{ 0, 0, content_.width, content_.height };
    if (!window_ || !hideTitleBar_) return r;
    const auto now = IsIconic(window_->Window()) ? std::nullopt : shape_;
    r = CropRect(frameSize_, cropper_.For(frameSize_, now, !changedAt_, GetTickCount64()));
    if (!r.width || r.x >= content_.width || r.y >= content_.height) return {};
    r.width = std::min(r.width, content_.width - r.x);
    r.height = std::min(r.height, content_.height - r.y);
    return r;
}

bool Capture::TakeFrame()
{
    wgc::Direct3D11CaptureFrame newest{ nullptr };
    while (auto next = pool_.TryGetNextFrame()) {
        if (newest) newest.Close();
        newest = next;
    }
    if (!newest) {
        // The last frame was cut off by a resize, and a still window sends no other.
        // A new session always starts with a whole frame.
        if (cutOffAt_ && GetTickCount64() > cutOffAt_ + kResizeWaitMs) {
            cutOffAt_ = 0;
            StartSession();
        }
        return false;
    }

    const auto size = newest.ContentSize();
    if (texture_ && (size.Width > poolSize_.Width + kDragStep || size.Height > poolSize_.Height + kDragStep)) {
        newest.Close();
        cutOffAt_ = GetTickCount64();
        poolSize_ = size;
        pool_.Recreate(gpu_.winrtDevice, kPixelFormat, kPoolFrames, poolSize_);
        return false; // The last picture stays: texture_ keeps it alive without its pool.
    }

    if (frame_) frame_.Close();
    frame_ = newest;
    auto access = frame_.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
    texture_ = nullptr;
    check_hresult(access->GetInterface(IID_PPV_ARGS(texture_.put())));

    frameSize_ = { uint32_t(std::max(size.Width, 1)), uint32_t(std::max(size.Height, 1)) };
    // The texture, not poolSize_: a frame may still come from before the pool got a new size.
    D3D11_TEXTURE2D_DESC held{};
    texture_->GetDesc(&held);
    content_ = { std::min(frameSize_.width, held.Width), std::min(frameSize_.height, held.Height) };
    cutOffAt_ = 0;
    if (size != poolSize_ && size.Width > 0 && size.Height > 0) {
        cutOffAt_ = GetTickCount64();
        // The window was resized: later frames come in the new size.
        poolSize_ = size;
        pool_.Recreate(gpu_.winrtDevice, kPixelFormat, kPoolFrames, poolSize_);
    }
    return true;
}

// Renderer

Renderer::Renderer(const Gpu& gpu, Size frame, DXGI_FORMAT format)
    : gpu_(gpu), frame_(frame), nv12_(format == DXGI_FORMAT_NV12)
{
    videoDevice_ = gpu.device.as<ID3D11VideoDevice>();
    videoContext_ = gpu.context.as<ID3D11VideoContext1>();

    D3D11_TEXTURE2D_DESC d{};
    d.Width = frame.width;
    d.Height = frame.height;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    check_hresult(gpu.device->CreateTexture2D(&d, nullptr, target_.put()));
    d.BindFlags = 0;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check_hresult(gpu.device->CreateTexture2D(&d, nullptr, readable_.put()));
}

void Renderer::Prepare(Size texture)
{
    if (processor_ && texture == input_) return;
    targetView_ = nullptr;
    processor_ = nullptr;
    enumerator_ = nullptr;

    D3D11_VIDEO_PROCESSOR_CONTENT_DESC d{};
    d.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    d.InputFrameRate = { kFramesPerSecond, 1 };
    d.InputWidth = texture.width;
    d.InputHeight = texture.height;
    d.OutputFrameRate = { kFramesPerSecond, 1 };
    d.OutputWidth = frame_.width;
    d.OutputHeight = frame_.height;
    d.Usage = D3D11_VIDEO_USAGE_OPTIMAL_QUALITY;
    check_hresult(videoDevice_->CreateVideoProcessorEnumerator(&d, enumerator_.put()));
    check_hresult(videoDevice_->CreateVideoProcessor(enumerator_.get(), 0, processor_.put()));

    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out{};
    out.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    check_hresult(videoDevice_->CreateVideoProcessorOutputView(target_.get(), enumerator_.get(), &out, targetView_.put()));

    // Show the picture as it is: no driver "enhancements".
    videoContext_->VideoProcessorSetStreamAutoProcessingMode(processor_.get(), 0, FALSE);
    videoContext_->VideoProcessorSetStreamFrameFormat(processor_.get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    videoContext_->VideoProcessorSetStreamColorSpace1(processor_.get(), 0, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    videoContext_->VideoProcessorSetOutputColorSpace1(processor_.get(),
        nv12_ ? DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
    D3D11_VIDEO_COLOR black{};
    black.RGBA.A = 1.0f;
    videoContext_->VideoProcessorSetOutputBackgroundColor(processor_.get(), FALSE, &black);
    input_ = texture;
}

void Renderer::Draw(ID3D11Texture2D* source, Rect part)
{
    D3D11_TEXTURE2D_DESC d{};
    source->GetDesc(&d);
    Prepare({ d.Width, d.Height });

    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC in{};
    in.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    com_ptr<ID3D11VideoProcessorInputView> view;
    check_hresult(videoDevice_->CreateVideoProcessorInputView(source, enumerator_.get(), &in, view.put()));

    const Rect fit = FitRect({ part.width, part.height }, frame_);
    const RECT from{ LONG(part.x), LONG(part.y), LONG(part.x + part.width), LONG(part.y + part.height) };
    const RECT to{ LONG(fit.x), LONG(fit.y), LONG(fit.x + fit.width), LONG(fit.y + fit.height) };
    const RECT all{ 0, 0, LONG(frame_.width), LONG(frame_.height) };
    videoContext_->VideoProcessorSetStreamSourceRect(processor_.get(), 0, TRUE, &from);
    videoContext_->VideoProcessorSetStreamDestRect(processor_.get(), 0, TRUE, &to);
    videoContext_->VideoProcessorSetOutputTargetRect(processor_.get(), TRUE, &all);

    D3D11_VIDEO_PROCESSOR_STREAM stream{};
    stream.Enable = TRUE;
    stream.pInputSurface = view.get();
    check_hresult(videoContext_->VideoProcessorBlt(processor_.get(), targetView_.get(), 0, 1, &stream));
    gpu_.context->CopyResource(readable_.get(), target_.get());
}

}
