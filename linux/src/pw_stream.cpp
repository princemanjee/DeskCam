#include "pw_stream.h"

#include "shadow.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <unistd.h>
#include <utility>

namespace deskcam {

namespace {
constexpr uint32_t kLargest = 16384; // Pixels on one side. What says more is not a screen.

std::string Why(int error)
{
    return std::string("PipeWire does not give the picture: ") + std::strerror(error < 0 ? -error : error);
}

const spa_pod* AskForFormat(spa_pod_builder& b, spa_video_format format)
{
    const spa_rectangle size{ 1280, 720 }, smallest{ 1, 1 }, largest{ kLargest, kLargest };
    // Pictures come when something changes, and no more than 30 a second. A slower monitor may say less.
    const spa_fraction whenever{ 0, 1 }, most{ 30, 1 }, least{ 1, 1 };
    return static_cast<const spa_pod*>(spa_pod_builder_add_object(&b,
        SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
        SPA_FORMAT_VIDEO_format, SPA_POD_Id(format),
        SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&size, &smallest, &largest),
        SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&whenever),
        SPA_FORMAT_VIDEO_maxFramerate, SPA_POD_CHOICE_RANGE_Fraction(&most, &least, &most)));
}

// A camera gets no choice: the best of its formats was chosen already.
const spa_pod* AskForFormat(spa_pod_builder& b, const CameraMode& mode)
{
    const auto raw = [&] {
        switch (mode.pixels) {
        case CameraPixels::Yuy2: return SPA_VIDEO_FORMAT_YUY2;
        case CameraPixels::Nv12: return SPA_VIDEO_FORMAT_NV12;
        case CameraPixels::I420: return SPA_VIDEO_FORMAT_I420;
        default: return SPA_VIDEO_FORMAT_BGRx;
        }
    };
    const spa_rectangle size{ mode.format.size.width, mode.format.size.height };
    const spa_fraction rate{ mode.pictures, mode.seconds };
    const bool packed = mode.pixels == CameraPixels::Mjpg;
    spa_pod_frame frame;
    spa_pod_builder_push_object(&b, &frame, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    spa_pod_builder_add(&b, SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype,
                        SPA_POD_Id(packed ? SPA_MEDIA_SUBTYPE_mjpg : SPA_MEDIA_SUBTYPE_raw), SPA_FORMAT_VIDEO_size,
                        SPA_POD_Rectangle(&size), 0);
    if (!packed) spa_pod_builder_add(&b, SPA_FORMAT_VIDEO_format, SPA_POD_Id(raw()), 0);
    if (rate.denom) spa_pod_builder_add(&b, SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&rate), 0);
    return static_cast<const spa_pod*>(spa_pod_builder_pop(&b, &frame));
}

// The part of the picture that `region` names. All of it, when it names nothing.
Rect Inside(const spa_region& region, Size size)
{
    const int64_t left = std::max<int64_t>(region.position.x, 0), top = std::max<int64_t>(region.position.y, 0);
    const int64_t right = std::min<int64_t>(int64_t(region.position.x) + region.size.width, size.width);
    const int64_t bottom = std::min<int64_t>(int64_t(region.position.y) + region.size.height, size.height);
    if (right <= left || bottom <= top) return { 0, 0, size.width, size.height };
    return { uint32_t(left), uint32_t(top), uint32_t(right - left), uint32_t(bottom - top) };
}
}

struct PwStream::Impl {
    Events events;
    pw_thread_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    pw_stream* stream = nullptr;
    pw_registry* registry = nullptr;
    spa_hook coreHook{}, registryHook{}, streamHook{};

    // Of PipeWire's thread.
    uint32_t node = PW_ID_ANY;
    std::optional<uint64_t> serial;
    std::optional<CameraMode> camera;
    Size size;
    bool bt709 = false, full = false; // The colours of a camera.
    bool seeThrough = false; // Whether the fourth byte says something.
    bool connected = false, first = false, over = false;
    bool active = true;  // What SetActive said last.
    bool asking = false; // Paused only to go on at once.
    Size cropped;
    spa_source* settled = nullptr; // A clock that runs from the last change of the size.

    mutable std::mutex lock;
    std::shared_ptr<Image> newest;

    ~Impl()
    {
        if (loop) pw_thread_loop_stop(loop);
        over = true; // What comes from here on is no news.
        if (settled) pw_loop_destroy_source(pw_thread_loop_get_loop(loop), settled);
        if (stream) pw_stream_destroy(stream);
        if (registry) pw_proxy_destroy(reinterpret_cast<pw_proxy*>(registry));
        if (core) pw_core_disconnect(core);
        if (context) pw_context_destroy(context);
        if (loop) pw_thread_loop_destroy(loop);
    }

    void End()
    {
        if (over) return;
        over = true;
        {
            const std::lock_guard hold(lock);
            newest.reset();
        }
        if (events.ended) events.ended();
    }

    // The stream itself says nothing when its node goes away: it only pauses.
    void Appeared(uint32_t id, const char* type, const spa_dict* about)
    {
        if (!serial || std::strcmp(type, PW_TYPE_INTERFACE_Node)) return;
        const char* text = about ? spa_dict_lookup(about, PW_KEY_OBJECT_SERIAL) : nullptr;
        if (text && text == std::to_string(*serial)) node = id;
    }

    void Vanished(uint32_t id)
    {
        if (id == node) End();
    }

    void StateChanged(pw_stream_state state)
    {
        if (state == PW_STREAM_STATE_PAUSED || state == PW_STREAM_STATE_STREAMING) connected = true;
        if (state == PW_STREAM_STATE_PAUSED && std::exchange(asking, false) && active) pw_stream_set_active(stream, true);
        if (state == PW_STREAM_STATE_ERROR || (state == PW_STREAM_STATE_UNCONNECTED && connected)) End();
    }

    // Also comes in the middle of a stream, when the size changes.
    void FormatChanged(const spa_pod* param)
    {
        size = {};
        spa_video_info_raw info{};
        if (!param) return;
        if (camera && camera->pixels == CameraPixels::Mjpg)
            info.size = { camera->format.size.width, camera->format.size.height }; // Each picture says it too.
        else if (spa_format_video_raw_parse(param, &info) < 0)
            return;
        if (!info.size.width || !info.size.height || info.size.width > kLargest || info.size.height > kLargest) return;
        size = { info.size.width, info.size.height };
        seeThrough = info.format == SPA_VIDEO_FORMAT_BGRA;
        bt709 = info.color_matrix == SPA_VIDEO_COLOR_MATRIX_BT709;
        full = info.color_range == SPA_VIDEO_COLOR_RANGE_0_255;

        uint8_t memory[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(memory, sizeof memory);
        const spa_pod* wishes[] = {
            // Plain memory only, so that no code for graphics cards is needed.
            static_cast<const spa_pod*>(spa_pod_builder_add_object(&b,
                SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
                SPA_PARAM_BUFFERS_dataType,
                SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemFd) | (1 << SPA_DATA_MemPtr)))),
            // The picture of a window can be as large as its monitor. Only this says where the window is.
            static_cast<const spa_pod*>(spa_pod_builder_add_object(&b,
                SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
                SPA_PARAM_META_type, SPA_POD_Id(SPA_META_VideoCrop),
                SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_region)))),
        };
        pw_stream_update_params(stream, wishes, std::size(wishes));
    }

    void Process()
    {
        if (camera) return ProcessCamera();
        // Every waiting picture is given back, and the newest one that is whole is taken.
        pw_buffer* taken = nullptr;
        Picture picture;
        while (pw_buffer* next = pw_stream_dequeue_buffer(stream)) {
            pw_buffer* old = next;
            if (const Picture whole = Whole(*next->buffer); whole.bgra) {
                old = std::exchange(taken, next);
                picture = whole;
            }
            if (old) pw_stream_queue_buffer(stream, old);
        }
        if (!taken) return;
        if (!over) Take(*taken->buffer, picture);
        pw_stream_queue_buffer(stream, taken);
    }

    // Every waiting picture is given back, and the newest one is taken if it is whole.
    void ProcessCamera()
    {
        pw_buffer* taken = nullptr;
        while (pw_buffer* next = pw_stream_dequeue_buffer(stream))
            if (pw_buffer* old = std::exchange(taken, next)) pw_stream_queue_buffer(stream, old);
        if (!taken) return;
        if (!over && size.width) {
            auto image = std::make_shared<Image>();
            image->bgra = std::make_unique_for_overwrite<uint8_t[]>(size_t(size.width) * size.height * 4);
            image->size = size;
            if (ToBgra(FromCamera(*taken->buffer), image->bgra.get())) Show(std::move(image));
        }
        pw_stream_queue_buffer(stream, taken);
    }

    // As in Whole, what the other side says is read once and not believed.
    CameraPicture FromCamera(const spa_buffer& buffer) const
    {
        CameraPicture picture{ camera->pixels, size, {}, bt709, full };
        for (uint32_t i = 0; i < std::min<uint32_t>(buffer.n_datas, std::size(picture.planes)); ++i) {
            const spa_data& data = buffer.datas[i];
            if (!data.data || !data.chunk) break;
            const spa_chunk chunk = *data.chunk;
            if (chunk.flags & SPA_CHUNK_FLAG_CORRUPTED || chunk.offset > data.maxsize || chunk.stride < 0) break;
            picture.planes[i] = { static_cast<const uint8_t*>(data.data) + chunk.offset,
                                  std::min(chunk.size, data.maxsize - chunk.offset), uint32_t(chunk.stride) };
        }
        return picture;
    }

    // The picture in a buffer, or none. The other side is another program, so nothing that it says about its memory is
    // believed, and each number is read once.
    Picture Whole(const spa_buffer& buffer) const
    {
        if (!size.width || buffer.n_datas < 1) return {};
        const spa_data& data = buffer.datas[0];
        if (!data.data || !data.chunk) return {};
        const spa_chunk chunk = *data.chunk;
        if (!chunk.size || chunk.flags & SPA_CHUNK_FLAG_CORRUPTED) return {};
        const int64_t row = int64_t(size.width) * 4, stride = chunk.stride ? chunk.stride : row;
        if (stride < row || chunk.offset + stride * (size.height - 1) + row > data.maxsize) return {};
        return { static_cast<const uint8_t*>(data.data) + chunk.offset, uint32_t(stride), size };
    }

    // After a new size, GNOME can draw the window stretched from the old one, and then nothing more while it is still.
    // Whoever starts anew gets a new picture. So once the size has settled, this does.
    void SizeChanged()
    {
        timespec soon{ 0, 100'000'000 };
        pw_loop_update_timer(pw_thread_loop_get_loop(loop), settled, &soon, nullptr, false);
    }

    void Settled()
    {
        // When it rests, it starts anew anyway.
        if (over || !active || pw_stream_get_state(stream, nullptr) != PW_STREAM_STATE_STREAMING) return;
        asking = true;
        pw_stream_set_active(stream, false);
    }

    void Take(const spa_buffer& buffer, const Picture& all)
    {
        Rect part{ 0, 0, size.width, size.height };
        if (const auto* crop = static_cast<const spa_meta_region*>(
                spa_buffer_find_meta_data(&buffer, SPA_META_VideoCrop, sizeof(spa_meta_region))))
            part = Inside(crop->region, size);
        if (first && !(Size{ part.width, part.height } == cropped)) SizeChanged();
        cropped = { part.width, part.height };
        if (seeThrough) part = WithoutShadow(all, part);

        const size_t row = size_t(part.width) * 4;
        auto image = std::make_shared<Image>();
        image->bgra = std::make_unique_for_overwrite<uint8_t[]>(row * part.height);
        image->size = { part.width, part.height };
        for (size_t y = 0; y < part.height; ++y)
            std::memcpy(&image->bgra[y * row], all.bgra + (part.y + y) * all.stride + size_t(part.x) * 4, row);
        Show(std::move(image));
    }

    void Show(std::shared_ptr<Image> image)
    {
        {
            const std::lock_guard hold(lock);
            std::swap(newest, image); // The one of before goes after the lock.
        }
        if (!std::exchange(first, true) && events.first) events.first();
    }
};

PwStream::PwStream(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

PwStream::~PwStream() = default;

std::unique_ptr<PwStream> PwStream::Open(const Target& target, Events events, std::string& problem)
{
    static const bool ready = (pw_init(nullptr, nullptr), true);
    (void)ready;

    auto impl = std::make_unique<Impl>();
    Impl& own = *impl;
    own.events = std::move(events);
    own.camera = target.camera;
    int remote = target.remote;
    const auto fail = [&] {
        problem = Why(errno);
        if (own.loop) pw_thread_loop_unlock(own.loop);
        if (remote >= 0) close(remote);
        return nullptr;
    };

    pw_thread_loop* const loop = pw_thread_loop_new("deskcam-screen", nullptr);
    if (!loop) return fail();
    own.loop = loop;
    pw_thread_loop_lock(loop);
    own.context = pw_context_new(pw_thread_loop_get_loop(loop), nullptr, 0);
    if (!own.context || pw_thread_loop_start(loop) < 0) return fail();

    own.settled = pw_loop_add_timer(pw_thread_loop_get_loop(loop),
                                    [](void* self, uint64_t) { static_cast<Impl*>(self)->Settled(); }, &own);
    if (!own.settled) return fail();

    // It closes the connection itself, also when this fails.
    own.core = remote >= 0 ? pw_context_connect_fd(own.context, std::exchange(remote, -1), nullptr, 0)
                           : pw_context_connect(own.context, nullptr, 0);
    if (!own.core) return fail();
    static const pw_core_events coreEvents = [] {
        pw_core_events e{};
        e.version = PW_VERSION_CORE_EVENTS;
        e.error = [](void* self, uint32_t id, int, int, const char*) {
            if (id == PW_ID_CORE) static_cast<Impl*>(self)->End(); // PipeWire itself is gone.
        };
        return e;
    }();
    pw_core_add_listener(own.core, &own.coreHook, &coreEvents, &own);

    own.serial = target.serial;
    if (!target.serial) own.node = target.node;
    own.registry = pw_core_get_registry(own.core, PW_VERSION_REGISTRY, 0);
    if (!own.registry) return fail();
    static const pw_registry_events registryEvents = [] {
        pw_registry_events e{};
        e.version = PW_VERSION_REGISTRY_EVENTS;
        e.global = [](void* self, uint32_t id, uint32_t, const char* type, uint32_t, const spa_dict* about) {
            static_cast<Impl*>(self)->Appeared(id, type, about);
        };
        e.global_remove = [](void* self, uint32_t id) { static_cast<Impl*>(self)->Vanished(id); };
        return e;
    }();
    pw_registry_add_listener(own.registry, &own.registryHook, &registryEvents, &own);

    const std::string object = std::to_string(target.serial.value_or(0));
    pw_properties* const about = pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture",
                                                   PW_KEY_MEDIA_ROLE, target.camera ? "Camera" : "Screen", nullptr);
    if (about && target.serial) pw_properties_set(about, PW_KEY_TARGET_OBJECT, object.c_str());
    own.stream = pw_stream_new(own.core, "DeskCam", about);
    if (!own.stream) return fail();
    static const pw_stream_events streamEvents = [] {
        pw_stream_events e{};
        e.version = PW_VERSION_STREAM_EVENTS;
        e.state_changed = [](void* self, pw_stream_state, pw_stream_state now, const char*) {
            static_cast<Impl*>(self)->StateChanged(now);
        };
        e.param_changed = [](void* self, uint32_t id, const spa_pod* param) {
            if (id == SPA_PARAM_Format) static_cast<Impl*>(self)->FormatChanged(param);
        };
        e.process = [](void* self) { static_cast<Impl*>(self)->Process(); };
        return e;
    }();
    pw_stream_add_listener(own.stream, &own.streamHook, &streamEvents, &own);

    uint8_t memory[1024];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(memory, sizeof memory);
    const spa_pod* formats[2];
    uint32_t count = 0;
    if (target.camera) {
        formats[count++] = AskForFormat(b, *target.camera);
    } else {
        formats[count++] = AskForFormat(b, SPA_VIDEO_FORMAT_BGRA);
        formats[count++] = AskForFormat(b, SPA_VIDEO_FORMAT_BGRx);
    }
    // Never another node when this one goes away: that could be a camera, or another one.
    const auto flags = pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS
                                       | PW_STREAM_FLAG_DONT_RECONNECT);
    const int result = pw_stream_connect(own.stream, PW_DIRECTION_INPUT, target.serial ? PW_ID_ANY : target.node,
                                         flags, formats, count);
    if (result < 0) {
        errno = -result;
        return fail();
    }
    pw_thread_loop_unlock(loop);
    return std::unique_ptr<PwStream>(new PwStream(std::move(impl)));
}

void PwStream::SetActive(bool active)
{
    pw_thread_loop_lock(impl_->loop);
    impl_->active = active;
    if (!impl_->over) pw_stream_set_active(impl_->stream, active);
    pw_thread_loop_unlock(impl_->loop);
}

std::shared_ptr<const Image> PwStream::Newest() const
{
    const std::lock_guard hold(impl_->lock);
    return impl_->newest;
}

}
