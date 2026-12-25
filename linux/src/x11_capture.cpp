#include "x11_capture.h"

#include "core/crop.h"
#include "frame_clock.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>
#include <poll.h>
#include <string_view>
#include <sys/eventfd.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <thread>
#include <unistd.h>
#include <xcb/composite.h>
#include <xcb/randr.h>
#include <xcb/shape.h>
#include <xcb/shm.h>
#include <xcb/xcb.h>
#include <xcb/xfixes.h>

namespace deskcam {

namespace {
using Clock = std::chrono::steady_clock;

// Until an app has drawn what the X server did not keep of its window. Before that, there can be parts of what lies
// over the window, which nobody chose to show.
constexpr std::chrono::milliseconds kSettle{ 200 };

// How often to ask where a monitor is. The X server does not tell of every change (tried: monitors made by RandR 1.5).
constexpr std::chrono::milliseconds kLookAgain{ 1000 };

struct Free {
    void operator()(void* reply) const { std::free(reply); }
};
template <class T> using Reply = std::unique_ptr<T, Free>;

// The answer to a request, or nothing. A window can go between any two of them, so an error is an answer like others.
#define ASK(c, request, ...) \
    Reply<request##_reply_t>(request##_reply(c, request(c __VA_OPT__(, ) __VA_ARGS__), nullptr))

struct Disconnect {
    void operator()(xcb_connection_t* c) const { xcb_disconnect(c); }
};
using Connection = std::unique_ptr<xcb_connection_t, Disconnect>;

struct Display {
    Connection connection;
    xcb_connection_t* c = nullptr;
    xcb_window_t root = 0;
};

// Nothing when there is no X server, or one without the extensions that are needed here.
std::optional<Display> Connect()
{
    Display display;
    int number = 0;
    display.connection.reset(xcb_connect(nullptr, &number));
    xcb_connection_t* const c = display.c = display.connection.get();
    if (xcb_connection_has_error(c)) return {};
    auto screens = xcb_setup_roots_iterator(xcb_get_setup(c));
    for (; number > 0 && screens.rem > 1; --number) xcb_screen_next(&screens);
    display.root = screens.data->root;
    // To ask for the version is also how to start with an extension. An extension that is missing would end the
    // connection, so that comes first.
    for (xcb_extension_t* const extension : { &xcb_composite_id, &xcb_randr_id, &xcb_shape_id, &xcb_shm_id, &xcb_xfixes_id })
        if (const auto* const there = xcb_get_extension_data(c, extension); !there || !there->present) return {};
    const auto randr = ASK(c, xcb_randr_query_version, 1, 5);
    const auto composite = ASK(c, xcb_composite_query_version, 0, 4);
    if (!randr || !(randr->major_version > 1 || randr->minor_version >= 5) || !composite
        || !(composite->major_version || composite->minor_version >= 2) || !ASK(c, xcb_xfixes_query_version, 4, 0)
        || !ASK(c, xcb_shape_query_version) || !ASK(c, xcb_shm_query_version))
        return {};
    return display;
}

xcb_atom_t Atom(xcb_connection_t* c, std::string_view name)
{
    const auto reply = ASK(c, xcb_intern_atom, 0, uint16_t(name.size()), name.data());
    return reply ? reply->atom : xcb_atom_t(XCB_ATOM_NONE);
}

Reply<xcb_get_property_reply_t> Property(xcb_connection_t* c, xcb_window_t window, xcb_atom_t name)
{
    return ASK(c, xcb_get_property, 0, window, name, XCB_ATOM_ANY, 0, 1 << 16);
}

std::vector<uint32_t> Numbers(xcb_connection_t* c, xcb_window_t window, xcb_atom_t name)
{
    const auto reply = Property(c, window, name);
    if (!reply || reply->format != 32) return {};
    const auto* const values = static_cast<const uint32_t*>(xcb_get_property_value(reply.get()));
    return { values, values + reply->value_len };
}

std::string Text(xcb_connection_t* c, xcb_window_t window, xcb_atom_t name)
{
    const auto reply = Property(c, window, name);
    if (!reply || reply->format != 8) return {};
    const std::string text(static_cast<const char*>(xcb_get_property_value(reply.get())), reply->value_len);
    if (reply->type != XCB_ATOM_STRING) return text;
    std::string utf8; // The old kind of text is Latin-1.
    for (const unsigned char letter : text) {
        if (letter < 128) utf8 += char(letter);
        else utf8 += { char(0xc0 | letter >> 6), char(0x80 | (letter & 63)) };
    }
    return utf8;
}

struct MonitorPlace {
    xcb_atom_t name;
    Rect place;
    bool main;
};

// Without what would be outside of the screen.
std::vector<MonitorPlace> Monitors(xcb_connection_t* c, xcb_window_t root)
{
    std::vector<MonitorPlace> all;
    const auto reply = ASK(c, xcb_randr_get_monitors, root, 1);
    const auto screen = ASK(c, xcb_get_geometry, root);
    if (!reply || !screen) return all;
    for (auto i = xcb_randr_get_monitors_monitors_iterator(reply.get()); i.rem; xcb_randr_monitor_info_next(&i)) {
        const int left = std::max<int>(i.data->x, 0), top = std::max<int>(i.data->y, 0);
        const int right = std::min<int>(i.data->x + i.data->width, screen->width);
        const int bottom = std::min<int>(i.data->y + i.data->height, screen->height);
        if (right > left && bottom > top)
            all.push_back({ i.data->name, { uint32_t(left), uint32_t(top), uint32_t(right - left), uint32_t(bottom - top) }, i.data->primary != 0 });
    }
    return all;
}

// The ancestor directly below the root: the window manager's frame, or the window itself when it has none.
xcb_window_t TopOf(xcb_connection_t* c, xcb_window_t window)
{
    for (;;) {
        const auto tree = ASK(c, xcb_query_tree, window);
        if (!tree) return 0;
        if (tree->parent == tree->root) return window;
        if (!tree->parent) return 0;
        window = tree->parent;
    }
}

// Memory that the X server writes its pictures into.
class Shared {
public:
    explicit Shared(xcb_connection_t* c) : c_(c) {}
    ~Shared() { Drop(); }
    Shared(const Shared&) = delete;
    Shared& operator=(const Shared&) = delete;

    bool Reserve(size_t bytes)
    {
        if (bytes <= size_) return true;
        Drop();
        const int id = shmget(IPC_PRIVATE, bytes, IPC_CREAT | 0600);
        if (id < 0) return false;
        void* const memory = shmat(id, nullptr, SHM_RDONLY);
        segment_ = xcb_generate_id(c_);
        const Reply<xcb_generic_error_t> error(xcb_request_check(c_, xcb_shm_attach_checked(c_, segment_, uint32_t(id), 0)));
        shmctl(id, IPC_RMID, nullptr); // It goes with the last of the two that use it.
        if (memory == reinterpret_cast<void*>(-1)) return false;
        if (error) {
            shmdt(memory);
            return false;
        }
        memory_ = static_cast<const uint8_t*>(memory);
        size_ = bytes;
        return true;
    }
    xcb_shm_seg_t Segment() const { return segment_; }
    const uint8_t* Data() const { return memory_; }

private:
    void Drop()
    {
        if (!memory_) return;
        xcb_shm_detach(c_, segment_);
        shmdt(memory_);
        memory_ = nullptr;
        size_ = 0;
    }

    xcb_connection_t* const c_;
    xcb_shm_seg_t segment_ = 0;
    const uint8_t* memory_ = nullptr;
    size_t size_ = 0;
};

// A window of which the X server keeps the whole content, also where it is covered.
struct Kept {
    xcb_window_t window = 0;
    xcb_pixmap_t pixmap = 0; // Its content since the last change of size. It stays when the window is minimised.
    Size size;               // Of that, with the border.
    uint32_t border = 0;
    std::vector<Rect> shape; // The parts of it that are the window, for one that is not a rectangle.
    bool stale = true;       // The window has another content than `pixmap`.
};

void Draw(const xcb_xfixes_get_cursor_image_reply_t& pointer, int left, int top, Image& image)
{
    const uint32_t* const from = xcb_xfixes_get_cursor_image_cursor_image(&pointer);
    for (int y = std::max(0, -top); y < pointer.height && top + y < int(image.size.height); ++y)
        for (int x = std::max(0, -left); x < pointer.width && left + x < int(image.size.width); ++x) {
            const uint32_t pixel = from[size_t(y) * pointer.width + size_t(x)];
            const uint32_t through = 255 - (pixel >> 24);
            uint8_t* const to = image.bgra.get() + (size_t(top + y) * image.size.width + size_t(left + x)) * 4;
            // Its colours are multiplied by how solid it is already.
            for (int i = 0; i < 3; ++i) to[i] = uint8_t(std::min(255u, (pixel >> (8 * i) & 255) + (to[i] * through + 127) / 255));
        }
}
}

std::string X11Gone(bool window)
{
    return window ? "The window was closed. Choose another source." : "The monitor is gone. Choose another source.";
}

std::vector<X11Target> ListX11Targets()
{
    const auto display = Connect();
    if (!display) return {};
    xcb_connection_t* const c = display->c;
    std::vector<X11Target> all;
    for (const auto& monitor : Monitors(c, display->root)) {
        const auto name = ASK(c, xcb_get_atom_name, monitor.name);
        if (!name) continue;
        const std::string size = std::to_string(monitor.place.width) + " x " + std::to_string(monitor.place.height);
        all.push_back({ false, monitor.name, "Monitor " + std::string(xcb_get_atom_name_name(name.get()), name->name_len)
                                                 + "  (" + size + (monitor.main ? ", main)" : ")") });
    }

    const auto name = Atom(c, "_NET_WM_NAME"), type = Atom(c, "_NET_WM_WINDOW_TYPE"), state = Atom(c, "_NET_WM_STATE"),
               process = Atom(c, "_NET_WM_PID"), panel = Atom(c, "_NET_WM_WINDOW_TYPE_DOCK"),
               desktop = Atom(c, "_NET_WM_WINDOW_TYPE_DESKTOP"), hidden = Atom(c, "_NET_WM_STATE_SKIP_TASKBAR");
    for (const xcb_window_t window : Numbers(c, display->root, Atom(c, "_NET_CLIENT_LIST"))) {
        const auto has = [&](xcb_atom_t property, uint32_t value) {
            const auto values = Numbers(c, window, property);
            return std::find(values.begin(), values.end(), value) != values.end();
        };
        if (has(type, panel) || has(type, desktop) || has(state, hidden) || has(process, uint32_t(getpid()))) continue;
        std::string title = Text(c, window, name);
        if (title.empty()) title = Text(c, window, XCB_ATOM_WM_NAME);
        if (!title.empty()) all.push_back({ true, window, std::move(title) });
    }
    return all;
}

struct X11Capture::Impl {
    Impl(X11Capture& owner, Display&& found, const X11Target& target, bool hide)
        : owner(owner), display(std::move(found)), c(display.c), root(display.root), target(target), shared(c), hide(hide),
          wake(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK))
    {
    }
    ~Impl()
    {
        over = true;
        Wake();
        if (thread.joinable()) thread.join();
        close(wake);
    }

    // The first look at the target. False when it is not there.
    bool Begin()
    {
        if (!target.window) return FindMonitor();
        ownFrame = Atom(c, "_GTK_FRAME_EXTENTS");
        client.window = target.id;
        // Before anything is asked about it, so that no change is missed.
        const uint32_t mask = XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE;
        xcb_change_window_attributes(c, client.window, XCB_CW_EVENT_MASK, &mask);
        xcb_shape_select_input(c, client.window, 1);
        FindInsets();
        return FindFrame();
    }

    // Where it is now. False when it is gone.
    bool FindMonitor()
    {
        look = Clock::now() + kLookAgain;
        for (const auto& monitor : Monitors(c, root))
            if (monitor.name == target.id) {
                place = monitor.place;
                return true;
            }
        return false;
    }

    bool FindFrame()
    {
        const xcb_window_t top = TopOf(c, client.window);
        if (!top) return false;
        if (top == frame.window) return true;
        Forget(frame);
        frame = {};
        frame.window = top;
        if (top != client.window) {
            const uint32_t mask = XCB_EVENT_MASK_STRUCTURE_NOTIFY;
            xcb_change_window_attributes(c, top, XCB_CW_EVENT_MASK, &mask);
            xcb_shape_select_input(c, top, 1);
            // The outer one first: what the window lacks is then taken from its own frame, and not from the screen.
            xcb_composite_redirect_window(c, top, XCB_COMPOSITE_REDIRECT_AUTOMATIC);
        }
        if (!kept) xcb_composite_redirect_window(c, client.window, XCB_COMPOSITE_REDIRECT_AUTOMATIC);
        kept = true;
        Settle();
        return true;
    }

    void Settle()
    {
        client.stale = frame.stale = true;
        settled = Clock::now() + kSettle;
    }

    // Of an app that draws its own bar, and a shadow around that. The window manager then draws nothing.
    void FindInsets()
    {
        const auto values = Numbers(c, client.window, ownFrame); // Left, right, top, bottom.
        insets = values.size() == 4 ? std::optional(Insets{ values[0], values[2], values[1], values[3] }) : std::nullopt;
    }

    void Forget(Kept& window)
    {
        if (window.pixmap) xcb_free_pixmap(c, window.pixmap);
        window.pixmap = 0;
    }

    // The content that the window has now. A minimised one has none, and then the one of before stays.
    void Name(Kept& window)
    {
        window.stale = false;
        const xcb_pixmap_t pixmap = xcb_generate_id(c);
        const Reply<xcb_generic_error_t> error(xcb_request_check(c, xcb_composite_name_window_pixmap_checked(c, window.window, pixmap)));
        if (error) return;
        // The size of the content itself. The window can have another one again.
        const auto size = ASK(c, xcb_get_geometry, pixmap);
        const auto now = ASK(c, xcb_get_geometry, window.window);
        Forget(window);
        window.pixmap = pixmap;
        window.size = size ? Size{ size->width, size->height } : Size{};
        window.border = now ? now->border_width : 0;
        FindShape(window);
    }

    void FindShape(Kept& window)
    {
        window.shape.clear();
        const auto extents = ASK(c, xcb_shape_query_extents, window.window);
        const auto parts = extents && extents->bounding_shaped ? ASK(c, xcb_shape_get_rectangles, window.window, XCB_SHAPE_SK_BOUNDING) : nullptr;
        if (!parts) {
            window.shape.push_back({ 0, 0, window.size.width, window.size.height });
            return;
        }
        const auto* const all = xcb_shape_get_rectangles_rectangles(parts.get());
        for (int i = 0; i < xcb_shape_get_rectangles_rectangles_length(parts.get()); ++i) {
            const int left = std::max(0, all[i].x + int(window.border)), top = std::max(0, all[i].y + int(window.border));
            const int right = std::min(int(window.size.width), all[i].x + int(window.border) + all[i].width);
            const int bottom = std::min(int(window.size.height), all[i].y + int(window.border) + all[i].height);
            if (right > left && bottom > top) window.shape.push_back({ uint32_t(left), uint32_t(top), uint32_t(right - left), uint32_t(bottom - top) });
        }
    }

    // False when the target is gone.
    bool Handle(const xcb_generic_event_t& event)
    {
        const uint8_t type = event.response_type & 127;
        const auto of = [&](xcb_window_t window) { return window == client.window ? &client : window == frame.window ? &frame : nullptr; };
        switch (type) {
        case XCB_CONFIGURE_NOTIFY: {
            const auto& e = reinterpret_cast<const xcb_configure_notify_event_t&>(event);
            Kept* const window = of(e.window);
            if (window && !(window->size == Size{ e.width + 2u * e.border_width, e.height + 2u * e.border_width })) window->stale = true;
            break;
        }
        case XCB_MAP_NOTIFY:
            Settle(); // The X server kept nothing of it, so the app has to draw it all again.
            break;
        case XCB_REPARENT_NOTIFY:
            if (reinterpret_cast<const xcb_reparent_notify_event_t&>(event).window == client.window) return FindFrame();
            break;
        case XCB_PROPERTY_NOTIFY:
            if (reinterpret_cast<const xcb_property_notify_event_t&>(event).atom == ownFrame) FindInsets();
            break;
        case XCB_DESTROY_NOTIFY:
            return reinterpret_cast<const xcb_destroy_notify_event_t&>(event).window != client.window;
        default:
            if (type == xcb_get_extension_data(c, &xcb_shape_id)->first_event + XCB_SHAPE_NOTIFY)
                if (Kept* const window = of(reinterpret_cast<const xcb_shape_notify_event_t&>(event).affected_window)) FindShape(*window);
        }
        return true;
    }

    void Run()
    {
        FrameClock clock(Clock::now());
        auto next = Clock::now();
        for (;;) {
            while (const auto event = Reply<xcb_generic_event_t>(xcb_poll_for_event(c)))
                if (!Handle(*event)) return End();
            if (over) return;
            if (xcb_connection_has_error(c)) return End();
            const auto now = Clock::now();
            if (!target.window && now >= look) {
                if (!FindMonitor()) return End();
                continue;
            }
            const bool stale = target.window && (client.stale || frame.stale);
            if (stale && now >= settled) {
                // Also while nobody looks: after it is minimised, it is too late.
                Name(client);
                if (frame.window != client.window) Name(frame);
                else frame.stale = false;
                continue;
            }
            if (active && now >= next) {
                Grab();
                next = clock.Next(Clock::now());
                continue; // The answers can have brought events, and poll() would not see those.
            }
            auto until = Clock::time_point::max();
            if (active) until = next;
            if (stale) until = std::min(until, settled);
            if (!target.window) until = std::min(until, look);
            const auto left = std::chrono::duration_cast<std::chrono::nanoseconds>(until - now).count();
            const timespec wait{ time_t(left / 1'000'000'000), long(left % 1'000'000'000) };
            pollfd fds[]{ { xcb_get_file_descriptor(c), POLLIN, 0 }, { wake, POLLIN, 0 } };
            xcb_flush(c);
            if (ppoll(fds, 2, until == Clock::time_point::max() ? nullptr : &wait, nullptr) < 0 && errno != EINTR) return End();
            uint64_t ignored;
            if (fds[1].revents) (void)!read(wake, &ignored, sizeof(ignored));
        }
    }

    void Grab()
    {
        xcb_drawable_t from = root;
        Rect part = place;
        const Kept* window = nullptr;
        if (target.window) {
            const bool inner = hide || insets || frame.window == client.window;
            window = inner ? &client : &frame;
            if (!window->pixmap) return;
            from = window->pixmap;
            part = { 0, 0, window->size.width, window->size.height };
            if (inner) {
                const uint32_t border = window->border;
                part = CropRect(window->size, { border, border, border, border });
                if (insets) {
                    const Rect without = CropRect({ part.width, part.height }, *insets);
                    if (without.width) part = { part.x + without.x, part.y + without.y, without.width, without.height };
                }
            }
        }
        if (!part.width || !part.height || !shared.Reserve(size_t(part.width) * part.height * 4)) return;

        // All at once, so that the pointer is where it was when the picture was taken.
        const auto pictureCookie = xcb_shm_get_image(c, from, int16_t(part.x), int16_t(part.y), uint16_t(part.width), uint16_t(part.height),
                                                     ~0u, XCB_IMAGE_FORMAT_Z_PIXMAP, shared.Segment(), 0);
        const auto pointerCookie = xcb_xfixes_get_cursor_image(c);
        const auto overCookie = xcb_query_pointer(c, root);
        const auto placeCookie = xcb_translate_coordinates(c, window ? window->window : root, root, 0, 0);
        const Reply<xcb_shm_get_image_reply_t> picture(xcb_shm_get_image_reply(c, pictureCookie, nullptr));
        const Reply<xcb_xfixes_get_cursor_image_reply_t> pointer(xcb_xfixes_get_cursor_image_reply(c, pointerCookie, nullptr));
        const Reply<xcb_query_pointer_reply_t> under(xcb_query_pointer_reply(c, overCookie, nullptr));
        const Reply<xcb_translate_coordinates_reply_t> at(xcb_translate_coordinates_reply(c, placeCookie, nullptr));
        if (!picture) return; // For example a monitor that is smaller now. The event for that is on its way.

        // Black where the window is not, for example outside of the round corners of its frame.
        const size_t bytes = size_t(part.width) * part.height * 4;
        auto image = std::make_shared<Image>(Image{ std::make_unique<uint8_t[]>(bytes), { part.width, part.height } });
        const std::vector<Rect> whole{ part };
        for (const Rect& piece : window ? window->shape : whole) {
            const uint32_t left = std::max(piece.x, part.x), right = std::min(piece.x + piece.width, part.x + part.width);
            const uint32_t bottom = std::min(piece.y + piece.height, part.y + part.height);
            if (left >= right) continue;
            for (uint32_t y = std::max(piece.y, part.y); y < bottom; ++y) {
                const size_t offset = (size_t(y - part.y) * part.width + (left - part.x)) * 4;
                std::memcpy(image->bgra.get() + offset, shared.Data() + offset, size_t(right - left) * 4);
            }
        }
        // Over a window only where the user sees that window, not where another one lies over it.
        if (pointer && under && at && (!window || under->child == frame.window)) {
            const int border = window ? int(window->border) : 0;
            Draw(*pointer, pointer->x - pointer->xhot - (at->dst_x - border + int(part.x)), pointer->y - pointer->yhot - (at->dst_y - border + int(part.y)), *image);
        }

        const std::lock_guard hold(lock);
        // The same one again saves the work of all who would use it.
        if (!fresh.exchange(false) && newest && newest->size == image->size && !std::memcmp(newest->bgra.get(), image->bgra.get(), bytes)) return;
        newest = std::move(image);
    }

    void End()
    {
        {
            const std::lock_guard hold(lock);
            newest = nullptr;
            gone = true;
        }
        emit owner.ended();
    }

    void Wake()
    {
        const uint64_t one = 1;
        (void)!write(wake, &one, sizeof(one));
    }

    X11Capture& owner;
    const Display display;
    xcb_connection_t* const c;
    const xcb_window_t root;
    const X11Target target;

    // For the thread, after Begin().
    Shared shared;
    Rect place;             // Of a monitor,
    Clock::time_point look; // and when to look for it again.
    Kept client, frame; // Of a window: itself, and what is directly below the root. They can be the same.
    bool kept = false;
    std::optional<Insets> insets;
    xcb_atom_t ownFrame = 0;
    Clock::time_point settled;

    std::atomic<bool> active = true, fresh = false, hide, over = false; // fresh: the next picture is the first after a pause.
    const int wake;
    mutable std::mutex lock; // For the two below.
    std::shared_ptr<const Image> newest;
    bool gone = false;
    std::thread thread;
};

X11Capture::X11Capture() = default;
X11Capture::~X11Capture() = default;

std::unique_ptr<X11Capture> X11Capture::Open(const X11Target& target, bool hideTitleBar, std::string& problem)
{
    auto display = Connect();
    if (!display) {
        problem = "This desktop does not let DeskCam show a window or monitor.";
        return nullptr;
    }
    // Four bytes a pixel, blue first, as nearly every desktop has it.
    const auto of = ASK(display->c, xcb_get_geometry, target.window ? target.id : display->root);
    if (of) {
        const xcb_setup_t* const setup = xcb_get_setup(display->c);
        bool fits = setup->image_byte_order == XCB_IMAGE_ORDER_LSB_FIRST && (of->depth == 24 || of->depth == 32);
        for (auto i = xcb_setup_pixmap_formats_iterator(setup); i.rem; xcb_format_next(&i))
            if (i.data->depth == of->depth && i.data->bits_per_pixel != 32) fits = false;
        if (!fits) {
            problem = "DeskCam cannot show this source, because it does not have 24-bit colour.";
            return nullptr;
        }
    }
    std::unique_ptr<X11Capture> capture(new X11Capture);
    capture->impl_ = std::make_unique<Impl>(*capture, std::move(*display), target, hideTitleBar);
    if (!of || !capture->impl_->Begin()) {
        problem = X11Gone(target.window);
        return nullptr;
    }
    capture->impl_->thread = std::thread([impl = capture->impl_.get()] { impl->Run(); });
    return capture;
}

bool X11Capture::IsWindow() const { return impl_->target.window; }

void X11Capture::SetActive(bool active)
{
    if (active && !impl_->active) impl_->fresh = true;
    impl_->active = active;
    impl_->Wake();
}

void X11Capture::SetHideTitleBar(bool hide) { impl_->hide = hide; }

std::shared_ptr<const Image> X11Capture::Newest() const
{
    const std::lock_guard hold(impl_->lock);
    return impl_->newest;
}

bool X11Capture::Ended() const
{
    const std::lock_guard hold(impl_->lock);
    return impl_->gone;
}

}
