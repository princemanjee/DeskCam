#include "made_up_screen.h"
#include "busy_wait.h"

#include <atomic>
#include <chrono>
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace deskcam {

using namespace std::chrono_literals;

struct MadeUpScreen::Impl {
    deskcam::Size size;
    bool seeThrough = true, ready = false;
    std::atomic<int> starts = 0;
    pw_thread_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    pw_stream* stream = nullptr;
    spa_hook hook{};

    const spa_pod* Format(spa_pod_builder& b) const
    {
        const spa_rectangle all{ size.width, size.height };
        const spa_fraction whenever{ 0, 1 }, most{ 60, 1 }, least{ 1, 1 };
        return static_cast<const spa_pod*>(spa_pod_builder_add_object(&b,
            SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
            SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
            SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format, SPA_POD_Id(seeThrough ? SPA_VIDEO_FORMAT_BGRA : SPA_VIDEO_FORMAT_BGRx),
            SPA_FORMAT_VIDEO_size, SPA_POD_Rectangle(&all),
            SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&whenever),
            SPA_FORMAT_VIDEO_maxFramerate, SPA_POD_CHOICE_RANGE_Fraction(&most, &least, &most)));
    }

    void FormatChanged(const spa_pod* param)
    {
        spa_video_info_raw info{};
        ready = param && spa_format_video_raw_parse(param, &info) >= 0 && info.size.width == size.width
            && info.size.height == size.height;
        if (!param) return;
        const int stride = int(size.width) * 4 + 64; // Some bytes after each row, as graphics cards have them.
        uint8_t memory[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(memory, sizeof memory);
        const spa_pod* params[] = {
            static_cast<const spa_pod*>(spa_pod_builder_add_object(&b,
                SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
                SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 8),
                SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
                SPA_PARAM_BUFFERS_size, SPA_POD_Int(stride * int(size.height)),
                SPA_PARAM_BUFFERS_stride, SPA_POD_Int(stride),
                SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(1 << SPA_DATA_MemFd))),
            static_cast<const spa_pod*>(spa_pod_builder_add_object(&b,
                SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
                SPA_PARAM_META_type, SPA_POD_Id(SPA_META_VideoCrop),
                SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_region)))),
        };
        pw_stream_update_params(stream, params, std::size(params));
    }

    bool Send(const std::function<void(spa_buffer&)>& fill)
    {
        bool asked = false;
        for (const auto end = std::chrono::steady_clock::now() + kBusy; std::chrono::steady_clock::now() < end;
             std::this_thread::sleep_for(2ms)) {
            pw_thread_loop_lock(loop);
            const bool sent = asked && !waiting;
            if (!asked && ready && pw_stream_get_state(stream, nullptr) == PW_STREAM_STATE_STREAMING
                && pw_stream_is_driving(stream)) {
                asked = true;
                waiting = &fill;
                pw_stream_trigger_process(stream); // Process comes next.
            }
            pw_thread_loop_unlock(loop);
            if (sent) return true;
        }
        pw_thread_loop_lock(loop);
        waiting = nullptr;
        pw_thread_loop_unlock(loop);
        return false;
    }

    void Process()
    {
        pw_buffer* const buffer = waiting ? pw_stream_dequeue_buffer(stream) : nullptr;
        if (!buffer) return;
        (*std::exchange(waiting, nullptr))(*buffer->buffer);
        pw_stream_queue_buffer(stream, buffer);
    }

    const std::function<void(spa_buffer&)>* waiting = nullptr;
};

MadeUpScreen::MadeUpScreen(Size size, bool seeThrough) : impl_(std::make_unique<Impl>())
{
    pw_init(nullptr, nullptr);
    Impl& own = *impl_;
    own.size = size, own.seeThrough = seeThrough;
    own.loop = pw_thread_loop_new("made-up-screen", nullptr);
    own.context = pw_context_new(pw_thread_loop_get_loop(own.loop), nullptr, 0);
    pw_thread_loop_start(own.loop);
    pw_thread_loop_lock(own.loop);
    own.core = pw_context_connect(own.context, nullptr, 0);
    if (!own.core) throw std::runtime_error("no PipeWire runs here");
    own.stream = pw_stream_new(own.core, "made-up-screen",
                               pw_properties_new(PW_KEY_MEDIA_CLASS, "Stream/Output/Video", nullptr));
    static const pw_stream_events events = [] {
        pw_stream_events e{};
        e.version = PW_VERSION_STREAM_EVENTS;
        e.param_changed = [](void* self, uint32_t id, const spa_pod* param) {
            if (id == SPA_PARAM_Format) static_cast<Impl*>(self)->FormatChanged(param);
        };
        e.state_changed = [](void* self, pw_stream_state, pw_stream_state now, const char*) {
            static_cast<Impl*>(self)->starts += now == PW_STREAM_STATE_STREAMING;
        };
        e.process = [](void* self) { static_cast<Impl*>(self)->Process(); };
        return e;
    }();
    pw_stream_add_listener(own.stream, &own.hook, &events, &own);
    uint8_t memory[1024];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(memory, sizeof memory);
    const spa_pod* format = own.Format(b);
    pw_stream_connect(own.stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                      pw_stream_flags(PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS), &format, 1);
    pw_thread_loop_unlock(own.loop);
    for (int i = 0; Node() == PW_ID_ANY || !Serial(); ++i) {
        if (i == 15000) throw std::runtime_error("PipeWire does not take the made-up screen");
        std::this_thread::sleep_for(2ms);
    }
}

MadeUpScreen::~MadeUpScreen()
{
    pw_thread_loop_stop(impl_->loop);
    pw_stream_destroy(impl_->stream);
    pw_core_disconnect(impl_->core);
    pw_context_destroy(impl_->context);
    pw_thread_loop_destroy(impl_->loop);
}

uint32_t MadeUpScreen::Node() const
{
    pw_thread_loop_lock(impl_->loop);
    const uint32_t id = pw_stream_get_node_id(impl_->stream);
    pw_thread_loop_unlock(impl_->loop);
    return id;
}

uint64_t MadeUpScreen::Serial() const
{
    pw_thread_loop_lock(impl_->loop);
    const char* text = pw_properties_get(pw_stream_get_properties(impl_->stream), PW_KEY_OBJECT_SERIAL);
    const uint64_t serial = text ? std::stoull(text) : 0;
    pw_thread_loop_unlock(impl_->loop);
    return serial;
}

int MadeUpScreen::Starts() const { return impl_->starts; }

bool MadeUpScreen::Watched() const
{
    pw_thread_loop_lock(impl_->loop);
    const bool watched = pw_stream_get_state(impl_->stream, nullptr) == PW_STREAM_STATE_STREAMING;
    pw_thread_loop_unlock(impl_->loop);
    return watched;
}

bool MadeUpScreen::Show(const Paint& paint, std::optional<Region> window)
{
    return impl_->Send([&](spa_buffer& buffer) {
        const uint32_t stride = impl_->size.width * 4 + 64;
        spa_data& data = buffer.datas[0];
        paint(static_cast<uint8_t*>(data.data), stride);
        *data.chunk = { 0, stride * impl_->size.height, int32_t(stride), 0 };
        if (auto* crop = static_cast<spa_meta_region*>(
                spa_buffer_find_meta_data(&buffer, SPA_META_VideoCrop, sizeof(spa_meta_region))))
            crop->region = window ? spa_region{ { window->x, window->y }, { window->width, window->height } }
                                  : spa_region{};
        else if (window)
            throw std::runtime_error("nobody asked where the window is");
    });
}

bool MadeUpScreen::ShowBroken(uint32_t bytes, int32_t stride)
{
    return impl_->Send([&](spa_buffer& buffer) { *buffer.datas[0].chunk = { 0, bytes, stride, 0 }; });
}

void MadeUpScreen::Resize(Size size)
{
    pw_thread_loop_lock(impl_->loop);
    impl_->size = size;
    impl_->ready = false;
    uint8_t memory[1024];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(memory, sizeof memory);
    const spa_pod* format = impl_->Format(b);
    pw_stream_update_params(impl_->stream, &format, 1);
    pw_thread_loop_unlock(impl_->loop);
}

}
