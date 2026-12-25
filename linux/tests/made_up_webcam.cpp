#include "made_up_webcam.h"

#include "jpeg.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <stdexcept>
#include <thread>

namespace deskcam {

using namespace std::chrono_literals;

std::vector<uint8_t> GreyPicture(CameraPixels pixels, Size size, uint8_t grey)
{
    const size_t all = size_t(size.width) * size.height;
    std::vector<uint8_t> picture;
    switch (pixels) {
    case CameraPixels::Yuy2:
        for (size_t i = 0; i < all; ++i) picture.push_back(grey), picture.push_back(128);
        break;
    case CameraPixels::Nv12:
    case CameraPixels::I420:
        picture.assign(all * 3 / 2, 128);
        std::fill_n(picture.begin(), all, grey);
        break;
    case CameraPixels::Bgrx:
        picture.assign(all * 4, uint8_t((grey - 16) * 255 / 219));
        break;
    case CameraPixels::Mjpg: {
        const auto full = uint8_t((grey - 16) * 255 / 219); // In these pictures the brightness goes from 0 to 255.
        picture = Jpeg(size, full, full, full);
        break;
    }
    }
    return picture;
}

struct MadeUpWebcam::Impl {
    About about;
    pw_thread_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    pw_stream* stream = nullptr;
    spa_source* clock = nullptr;
    spa_hook hook{};
    mutable std::mutex lock;
    CameraMode now;
    std::vector<uint8_t> picture; // Empty until the format is known.
    uint8_t grey = 235;
    std::atomic<bool> silent = false, on = false;
    std::atomic<int> starts = 0;

    static uint32_t Raw(CameraPixels pixels)
    {
        switch (pixels) {
        case CameraPixels::Yuy2: return SPA_VIDEO_FORMAT_YUY2;
        case CameraPixels::Nv12: return SPA_VIDEO_FORMAT_NV12;
        case CameraPixels::I420: return SPA_VIDEO_FORMAT_I420;
        default: return SPA_VIDEO_FORMAT_BGRx;
        }
    }

    static const spa_pod* Format(spa_pod_builder& b, const CameraMode& mode)
    {
        const spa_rectangle size{ mode.format.size.width, mode.format.size.height };
        const spa_fraction rate{ mode.pictures, mode.seconds };
        const bool packed = mode.pixels == CameraPixels::Mjpg;
        spa_pod_frame frame;
        spa_pod_builder_push_object(&b, &frame, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
        spa_pod_builder_add(&b, SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype,
                            SPA_POD_Id(packed ? SPA_MEDIA_SUBTYPE_mjpg : SPA_MEDIA_SUBTYPE_raw), 0);
        if (!packed) spa_pod_builder_add(&b, SPA_FORMAT_VIDEO_format, SPA_POD_Id(Raw(mode.pixels)), 0);
        spa_pod_builder_add(&b, SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&size), SPA_FORMAT_VIDEO_framerate,
                            SPA_POD_Fraction(&rate), 0);
        return static_cast<const spa_pod*>(spa_pod_builder_pop(&b, &frame));
    }

    void FormatChanged(const spa_pod* param)
    {
        const std::lock_guard hold(lock);
        picture.clear();
        uint32_t type = 0, subtype = 0;
        if (!param || spa_format_parse(param, &type, &subtype) < 0) return;
        spa_rectangle size{};
        spa_fraction rate{};
        uint32_t raw = 0;
        spa_pod_parse_object(param, SPA_TYPE_OBJECT_Format, nullptr, SPA_FORMAT_VIDEO_format, SPA_POD_OPT_Id(&raw),
                             SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&size), SPA_FORMAT_VIDEO_framerate,
                             SPA_POD_Fraction(&rate));
        for (const auto& mode : about.modes)
            if (mode.format.size == Size{ size.width, size.height } && mode.pictures == rate.num
                && (subtype == SPA_MEDIA_SUBTYPE_mjpg ? mode.pixels == CameraPixels::Mjpg
                                                      : mode.pixels != CameraPixels::Mjpg && Raw(mode.pixels) == raw))
                now = mode;
        picture = GreyPicture(now.pixels, now.format.size, grey);

        const int bytes = int(size.width * size.height * 4);
        uint8_t memory[512];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(memory, sizeof memory);
        const spa_pod* buffers = static_cast<const spa_pod*>(spa_pod_builder_add_object(&b,
            SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
            SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 8),
            SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
            SPA_PARAM_BUFFERS_size, SPA_POD_Int(bytes),
            SPA_PARAM_BUFFERS_stride, SPA_POD_Int(0),
            SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(1 << SPA_DATA_MemFd)));
        pw_stream_update_params(stream, &buffers, 1);
    }

    void Process()
    {
        pw_buffer* const buffer = pw_stream_dequeue_buffer(stream);
        if (!buffer) return;
        const std::lock_guard hold(lock);
        spa_data& data = buffer->buffer->datas[0];
        const size_t bytes = std::min<size_t>(picture.size(), data.maxsize);
        std::memcpy(data.data, picture.data(), bytes);
        *data.chunk = { 0, uint32_t(bytes), 0, 0 };
        pw_stream_queue_buffer(stream, buffer);
    }
};

MadeUpWebcam::MadeUpWebcam(const About& about) : impl_(std::make_unique<Impl>())
{
    pw_init(nullptr, nullptr);
    Impl& own = *impl_;
    own.about = about;
    own.loop = pw_thread_loop_new("made-up-webcam", nullptr);
    own.context = pw_context_new(pw_thread_loop_get_loop(own.loop), nullptr, 0);
    pw_thread_loop_start(own.loop);
    pw_thread_loop_lock(own.loop);
    own.core = pw_context_connect(own.context, nullptr, 0);
    if (!own.core) throw std::runtime_error("no PipeWire runs here");
    auto* const what = pw_properties_new(PW_KEY_MEDIA_CLASS, "Video/Source", PW_KEY_NODE_NAME, "made-up-webcam",
                                         PW_KEY_NODE_DESCRIPTION, about.name.c_str(), nullptr);
    if (!about.path.empty()) pw_properties_set(what, "api.v4l2.path", about.path.c_str());
    own.stream = pw_stream_new(own.core, "made-up-webcam", what);
    static const pw_stream_events events = [] {
        pw_stream_events e{};
        e.version = PW_VERSION_STREAM_EVENTS;
        e.param_changed = [](void* self, uint32_t id, const spa_pod* param) {
            if (id == SPA_PARAM_Format) static_cast<Impl*>(self)->FormatChanged(param);
        };
        e.state_changed = [](void* self, pw_stream_state, pw_stream_state now, const char*) {
            auto* const impl = static_cast<Impl*>(self);
            impl->on = now == PW_STREAM_STATE_STREAMING;
            impl->starts += impl->on;
        };
        e.process = [](void* self) { static_cast<Impl*>(self)->Process(); };
        return e;
    }();
    pw_stream_add_listener(own.stream, &own.hook, &events, &own);
    std::vector<uint8_t> memory(256 * about.modes.size() + 256);
    spa_pod_builder b = SPA_POD_BUILDER_INIT(memory.data(), uint32_t(memory.size()));
    std::vector<const spa_pod*> formats;
    for (const auto& mode : about.modes) formats.push_back(Impl::Format(b, mode));
    pw_stream_connect(own.stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                      pw_stream_flags(PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS), formats.data(), uint32_t(formats.size()));
    own.clock = pw_loop_add_timer(pw_thread_loop_get_loop(own.loop), [](void* self, uint64_t) {
        auto* const impl = static_cast<Impl*>(self);
        if (impl->on && !impl->silent && pw_stream_is_driving(impl->stream)) pw_stream_trigger_process(impl->stream);
    }, &own);
    timespec each{ 0, 1'000'000'000 / 30 };
    pw_loop_update_timer(pw_thread_loop_get_loop(own.loop), own.clock, &each, &each, false);
    pw_thread_loop_unlock(own.loop);
}

MadeUpWebcam::~MadeUpWebcam()
{
    pw_thread_loop_stop(impl_->loop);
    pw_loop_destroy_source(pw_thread_loop_get_loop(impl_->loop), impl_->clock);
    pw_stream_destroy(impl_->stream);
    pw_core_disconnect(impl_->core);
    pw_context_destroy(impl_->context);
    pw_thread_loop_destroy(impl_->loop);
}

void MadeUpWebcam::SetGrey(uint8_t grey)
{
    const std::lock_guard hold(impl_->lock);
    impl_->grey = grey;
    if (!impl_->picture.empty()) impl_->picture = GreyPicture(impl_->now.pixels, impl_->now.format.size, grey);
}

void MadeUpWebcam::SetSilent(bool silent) { impl_->silent = silent; }

void MadeUpWebcam::Break()
{
    pw_thread_loop_lock(impl_->loop);
    pw_stream_set_error(impl_->stream, -EIO, "it broke");
    pw_thread_loop_unlock(impl_->loop);
}

bool MadeUpWebcam::On() const { return impl_->on; }
int MadeUpWebcam::Starts() const { return impl_->starts; }

CameraMode MadeUpWebcam::Now() const
{
    const std::lock_guard hold(impl_->lock);
    return impl_->now;
}

}
