#include "app/live_picture.h"

#include "app/camera_capture.h"
#include "app/feed.h"

#include <cstring>

namespace deskcam {

namespace {
constexpr uint64_t kFirstFrameMs = 400; // After this the old source is blanked.
constexpr uint64_t kRetryMs = 500;      // Pause after a capture or GPU error.

Planes PlanesOf(const std::vector<uint8_t>& nv12, Size size)
{
    return { nv12.data(), nv12.data() + size_t(size.width) * size.height, size.width };
}
}

void LivePicture::ShowBlack(Size size, const std::function<void(const Planes&)>& show)
{
    if (black_.size() != Nv12Bytes(size)) black_ = BlackNv12(size);
    show(PlanesOf(black_, size));
}

void LivePicture::Next(Size size, const Chosen& chosen, const std::atomic<bool>& hideTitleBar, bool again,
    const std::function<void(const Planes&)>& show)
{
    bool draw = again;
    if (!gpu_) gpu_ = std::make_unique<Gpu>();
    if (!renderer_ || renderer_->Frame() != size) {
        renderer_ = std::make_unique<Renderer>(*gpu_, size, DXGI_FORMAT_NV12);
        if (capture_) capture_->For(size);
        draw = true;
    }
    if (version_ != chosen.version) {
        capture_ = nullptr;
        if (chosen.source) capture_ = StartCapture(*gpu_, *chosen.source, hideTitleBar, size);
        version_ = chosen.version;
        // Never leave the last source on air when the new one is minimised and draws nothing.
        blankAt_ = GetTickCount64() + (chosen.source ? kFirstFrameMs : 0);
    }

    if (capture_ && capture_->Poll()) {
        draw = true;
        blankAt_ = 0;
    }
    if (capture_ && capture_->Texture()) {
        if (draw && !capture_->Picture().width)
            ShowBlack(size, show);
        else if (draw)
            renderer_->Render(capture_->Texture(), capture_->Picture(), [&](const D3D11_MAPPED_SUBRESOURCE& map) {
                const auto y = static_cast<const uint8_t*>(map.pData);
                show({ y, y + size_t(map.RowPitch) * size.height, map.RowPitch });
            });
    } else if (blankAt_ && GetTickCount64() >= blankAt_) {
        ShowBlack(size, show);
        blankAt_ = 0;
    } else if (draw && !blankAt_) {
        ShowBlack(size, show);
    }
}

bool SourcePictures::Next(Size size, std::vector<uint8_t>& nv12)
{
    if (GetTickCount64() < retryAt_) return false;
    bool shown = false;
    try {
        if (!live_) live_ = std::make_unique<LivePicture>();
        live_->Next(size, chosen_(), hideTitleBar_, false, [&](const Planes& p) {
            nv12.resize(Nv12Bytes(size));
            uint8_t* to = nv12.data();
            for (uint32_t row = 0; row < size.height; ++row, to += size.width) memcpy(to, p.y + size_t(p.pitch) * row, size.width);
            for (uint32_t row = 0; row < size.height / 2; ++row, to += size.width) memcpy(to, p.uv + size_t(p.pitch) * row, size.width);
            shown = true;
        });
    } catch (...) {
        // The GPU was reset, or the source cannot be captured now. Start over.
        OutputDebugStringW((L"DeskCam: " + std::wstring(winrt::to_message()) + L"\n").c_str());
        live_ = nullptr;
        retryAt_ = GetTickCount64() + kRetryMs;
        nv12 = BlackNv12(size);
        return true;
    }
    return shown;
}

void SourcePictures::Rest()
{
    live_ = nullptr;
    retryAt_ = 0;
}

}
