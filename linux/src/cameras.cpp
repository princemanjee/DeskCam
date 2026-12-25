#include "cameras.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <pipewire/pipewire.h>
#include <spa/node/command.h>
#include <spa/param/video/format-utils.h>
#include <spa/pod/iter.h>
#include <utility>

namespace deskcam {

namespace {
constexpr size_t kMost = 4096; // Formats that one camera may have. What says more is not a camera.

bool Same(const spa_rectangle& a, const spa_rectangle& b) { return a.width == b.width && a.height == b.height; }
bool Same(const spa_fraction& a, const spa_fraction& b) { return uint64_t(a.num) * b.denom == uint64_t(b.num) * a.denom; }
bool Same(uint32_t a, uint32_t b) { return a == b; }

// Whether a range has this value. `values` are what it says: its default, least and most, and with `steps` its step.
bool Has(const spa_rectangle* values, const spa_rectangle& v, bool steps)
{
    const spa_rectangle &least = values[1], &most = values[2];
    if (v.width < least.width || v.width > most.width || v.height < least.height || v.height > most.height) return false;
    const auto on = [&](uint32_t from, uint32_t step) { return !steps || !step || from % step == 0; };
    return on(v.width - least.width, steps ? values[3].width : 0) && on(v.height - least.height, steps ? values[3].height : 0);
}
bool Has(const spa_fraction* values, const spa_fraction& v, bool)
{
    const auto less = [](const spa_fraction& a, const spa_fraction& b) { return uint64_t(a.num) * b.denom < uint64_t(b.num) * a.denom; };
    return !less(v, values[1]) && !less(values[2], v);
}
bool Has(const uint32_t*, uint32_t, bool) { return false; }

// What this part of a format can be. A range stands for its two ends and those of `wanted` that it has.
template <class T> std::vector<T> Values(const spa_pod* format, uint32_t key, uint32_t type, std::initializer_list<T> wanted = {})
{
    const spa_pod_prop* const property = spa_pod_find_prop(format, nullptr, key);
    if (!property) return {};
    uint32_t count = 0, choice = SPA_CHOICE_None;
    const spa_pod* const value = spa_pod_get_values(&property->value, &count, &choice);
    if (!value || value->type != type || value->size != sizeof(T) || !count) return {};
    const T* const all = static_cast<const T*>(SPA_POD_BODY_CONST(value));

    std::vector<T> values;
    const auto add = [&](const T& v) {
        if (std::none_of(values.begin(), values.end(), [&](const T& other) { return Same(v, other); })) values.push_back(v);
    };
    const bool steps = choice == SPA_CHOICE_Step;
    if (steps || choice == SPA_CHOICE_Range) {
        if (count < (steps ? 4u : 3u)) return {};
        for (const T& v : wanted)
            if (Has(all, v, steps)) add(v);
        add(all[1]), add(all[2]);
    } else {
        // Of a list, the first one is what the camera likes best. It is there again among the others.
        for (uint32_t i = 0; i < (choice == SPA_CHOICE_Enum ? std::min<uint32_t>(count, kMost) : 1); ++i) add(all[i]);
    }
    return values;
}

// The formats that one entry of a camera stands for, without those that DeskCam cannot show.
void AddModes(std::vector<CameraMode>& modes, const spa_pod* format)
{
    uint32_t type = 0, subtype = 0;
    if (!format || spa_format_parse(format, &type, &subtype) < 0 || type != SPA_MEDIA_TYPE_video) return;
    std::vector<CameraPixels> pixels;
    if (subtype == SPA_MEDIA_SUBTYPE_mjpg) {
        pixels = { CameraPixels::Mjpg };
    } else if (subtype == SPA_MEDIA_SUBTYPE_raw) {
        for (const uint32_t id : Values<uint32_t>(format, SPA_FORMAT_VIDEO_format, SPA_TYPE_Id)) {
            if (id == SPA_VIDEO_FORMAT_YUY2) pixels.push_back(CameraPixels::Yuy2);
            if (id == SPA_VIDEO_FORMAT_NV12) pixels.push_back(CameraPixels::Nv12);
            if (id == SPA_VIDEO_FORMAT_I420) pixels.push_back(CameraPixels::I420);
            if (id == SPA_VIDEO_FORMAT_BGRx) pixels.push_back(CameraPixels::Bgrx);
        }
    }
    const auto sizes = Values<spa_rectangle>(format, SPA_FORMAT_VIDEO_size, SPA_TYPE_Rectangle, { { 1280, 720 }, { 1920, 1080 } });
    auto rates = Values<spa_fraction>(format, SPA_FORMAT_VIDEO_framerate, SPA_TYPE_Fraction, { { 30, 1 } });
    if (rates.empty()) rates.push_back({ 30, 0 });
    for (const auto p : pixels)
        for (const auto& size : sizes)
            for (const auto& rate : rates) {
                if (modes.size() == kMost) return;
                // One that says no rate gives what it can, which for a camera is 30.
                const double each = rate.num && rate.denom ? double(rate.num) / rate.denom : 30;
                modes.push_back({ p, { { size.width, size.height }, each, p == CameraPixels::Mjpg }, rate.num, rate.denom });
            }
}
}

struct CameraList::Impl {
    // Every camera, also our own.
    struct Node {
        Impl* list = nullptr;
        Camera camera;
        bool shown = false; // What it says about itself is there, and it is not ours.
        pw_node_state state = PW_NODE_STATE_CREATING;
        bool resting = false; // To be switched off when it is idle.
        pw_proxy* proxy = nullptr;
        spa_hook hook{};
        std::function<void(std::vector<CameraMode>)> answer;
        int asked = 0; // PipeWire's number of the question.
        std::vector<CameraMode> modes;

        ~Node()
        {
            if (proxy) spa_hook_remove(&hook), pw_proxy_destroy(proxy);
        }
        pw_node* Remote() const { return reinterpret_cast<pw_node*>(proxy); }
        void Rest()
        {
            if (!resting || state != PW_NODE_STATE_IDLE) return;
            resting = false;
            const spa_command suspend = SPA_NODE_COMMAND_INIT(SPA_NODE_COMMAND_Suspend);
            pw_node_send_command(Remote(), &suspend);
        }
    };

    std::function<void()> changed;
    std::function<bool(const std::string&)> ours;
    pw_thread_loop* loop = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    pw_registry* registry = nullptr;
    spa_hook coreHook{}, registryHook{};
    std::vector<std::unique_ptr<Node>> nodes; // Of PipeWire's thread, as is all above.

    mutable std::mutex lock;
    std::vector<Camera> now;
    bool over = false;

    ~Impl()
    {
        if (loop) pw_thread_loop_stop(loop);
        nodes.clear();
        if (registry) pw_proxy_destroy(reinterpret_cast<pw_proxy*>(registry));
        if (core) pw_core_disconnect(core);
        if (context) pw_context_destroy(context);
        if (loop) pw_thread_loop_destroy(loop);
    }

    void Tell()
    {
        std::vector<Camera> cameras;
        for (const auto& node : nodes)
            if (node->shown) cameras.push_back(node->camera);
        {
            const std::lock_guard hold(lock);
            if (cameras == now) return;
            now = std::move(cameras);
        }
        changed();
    }

    void End()
    {
        {
            const std::lock_guard hold(lock);
            if (std::exchange(over, true)) return;
            now.clear();
        }
        changed();
    }

    Node* Find(uint64_t serial)
    {
        const auto at = std::find_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n->shown && n->camera.serial == serial; });
        return at == nodes.end() ? nullptr : at->get();
    }

    void Appeared(uint32_t id, const char* type, const spa_dict* about)
    {
        const char* const kind = about ? spa_dict_lookup(about, PW_KEY_MEDIA_CLASS) : nullptr;
        if (std::strcmp(type, PW_TYPE_INTERFACE_Node) || !kind || std::strcmp(kind, "Video/Source")) return;
        const char* const serial = spa_dict_lookup(about, PW_KEY_OBJECT_SERIAL);
        if (!serial) return;
        auto node = std::make_unique<Node>();
        node->list = this;
        node->camera.serial = std::strtoull(serial, nullptr, 10);
        node->camera.node = id;
        // Only the node itself says which device it is.
        node->proxy = static_cast<pw_proxy*>(pw_registry_bind(registry, id, type, PW_VERSION_NODE, 0));
        if (!node->proxy) return;
        static const pw_node_events events = [] {
            pw_node_events e{};
            e.version = PW_VERSION_NODE_EVENTS;
            e.info = [](void* self, const pw_node_info* info) {
                auto* const own = static_cast<Node*>(self);
                own->list->Said(*own, *info);
            };
            e.param = [](void* self, int, uint32_t what, uint32_t, uint32_t, const spa_pod* param) {
                auto* const own = static_cast<Node*>(self);
                if (what == SPA_PARAM_EnumFormat && own->answer) AddModes(own->modes, param);
            };
            return e;
        }();
        pw_node_add_listener(node->Remote(), &node->hook, &events, node.get());
        nodes.push_back(std::move(node));
    }

    void Said(Node& node, const pw_node_info& info)
    {
        node.state = info.state;
        node.Rest();
        if (node.shown || !(info.change_mask & PW_NODE_CHANGE_MASK_PROPS) || !info.props) return;
        const auto text = [&](const char* key) {
            const char* const value = spa_dict_lookup(info.props, key);
            return std::string(value ? value : "");
        };
        node.camera.name = text(PW_KEY_NODE_DESCRIPTION);
        if (node.camera.name.empty()) node.camera.name = text(PW_KEY_NODE_NAME);
        // Names in PipeWire are UTF-8. Ours has nothing else than ASCII, so the bytes will do.
        const std::string path = text("api.v4l2.path");
        node.shown = !IsOwnCamera(std::wstring(node.camera.name.begin(), node.camera.name.end())) && !(!path.empty() && ours(path));
        Tell();
    }

    void Vanished(uint32_t id)
    {
        if (std::erase_if(nodes, [&](const auto& node) { return node->camera.node == id; })) Tell();
    }

    // All that was asked before is answered.
    void Done(int number)
    {
        for (const auto& node : nodes)
            if (node->answer && node->asked == number) {
                std::exchange(node->answer, {})(std::exchange(node->modes, {}));
                return;
            }
    }
};

CameraList::CameraList(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

CameraList::~CameraList() = default;

std::unique_ptr<CameraList> CameraList::Open(std::function<void()> changed, std::function<bool(const std::string& path)> ours)
{
    static const bool ready = (pw_init(nullptr, nullptr), true);
    (void)ready;

    auto impl = std::make_unique<Impl>();
    Impl& own = *impl;
    own.changed = std::move(changed);
    own.ours = std::move(ours);
    own.loop = pw_thread_loop_new("deskcam-cameras", nullptr);
    if (!own.loop) return nullptr;
    own.context = pw_context_new(pw_thread_loop_get_loop(own.loop), nullptr, 0);
    if (!own.context) return nullptr;
    own.core = pw_context_connect(own.context, nullptr, 0);
    if (!own.core) return nullptr;
    static const pw_core_events coreEvents = [] {
        pw_core_events e{};
        e.version = PW_VERSION_CORE_EVENTS;
        e.done = [](void* self, uint32_t id, int number) {
            if (id == PW_ID_CORE) static_cast<Impl*>(self)->Done(number);
        };
        e.error = [](void* self, uint32_t id, int, int result, const char*) {
            // Others are about one camera, which can go at any time.
            if (id == PW_ID_CORE && result == -EPIPE) static_cast<Impl*>(self)->End();
        };
        return e;
    }();
    pw_core_add_listener(own.core, &own.coreHook, &coreEvents, &own);
    own.registry = pw_core_get_registry(own.core, PW_VERSION_REGISTRY, 0);
    if (!own.registry) return nullptr;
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
    if (pw_thread_loop_start(own.loop) < 0) return nullptr;
    return std::unique_ptr<CameraList>(new CameraList(std::move(impl)));
}

std::vector<CameraList::Camera> CameraList::Now() const
{
    const std::lock_guard hold(impl_->lock);
    return impl_->now;
}

bool CameraList::Over() const
{
    const std::lock_guard hold(impl_->lock);
    return impl_->over;
}

void CameraList::AskModes(uint64_t serial, std::function<void(std::vector<CameraMode>)> answer)
{
    pw_thread_loop_lock(impl_->loop);
    if (auto* const node = impl_->Find(serial)) {
        node->answer = std::move(answer);
        node->modes.clear();
        pw_node_enum_params(node->Remote(), 0, SPA_PARAM_EnumFormat, 0, UINT32_MAX, nullptr);
        node->asked = pw_core_sync(impl_->core, PW_ID_CORE, 0);
    }
    pw_thread_loop_unlock(impl_->loop);
}

void CameraList::SetUsed(uint64_t serial, bool used)
{
    pw_thread_loop_lock(impl_->loop);
    if (auto* const node = impl_->Find(serial)) {
        node->resting = !used;
        node->Rest();
    }
    pw_thread_loop_unlock(impl_->loop);
}

}
