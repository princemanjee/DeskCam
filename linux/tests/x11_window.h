// A window on the X server of the tests, drawn so that every pixel says where it belongs. Needs a window manager
// (linux/tests/x11.sh).
#pragma once
#include "../../tests/check.h"
#include "composer.h"
#include "pw_stream.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <xcb/xcb.h>

namespace deskcam {

// The content of a test window. Red is the same everywhere, and in no colour of the title bar or of the desktop.
inline constexpr uint32_t kRed = 0x5a;
inline uint32_t PatternAt(uint32_t x, uint32_t y) { return kRed << 16 | (y & 255) << 8 | (x & 255); }
inline uint32_t PixelOf(const Image& image, uint32_t x, uint32_t y)
{
    uint32_t pixel;
    std::memcpy(&pixel, image.bgra.get() + (size_t(y) * image.size.width + x) * 4, 4);
    return pixel & 0xffffff;
}

template <class T> struct Freed {
    void operator()(T* reply) const { std::free(reply); }
};
template <class T> std::unique_ptr<T, Freed<T>> Own(T* reply) { return std::unique_ptr<T, Freed<T>>(reply); }

// A connection of a test, as another program has one.
class XClient {
public:
    XClient() : c(xcb_connect(nullptr, nullptr))
    {
        CHECK(!xcb_connection_has_error(c));
        root = xcb_setup_roots_iterator(xcb_get_setup(c)).data->root;
    }
    ~XClient() { xcb_disconnect(c); }
    XClient(const XClient&) = delete;
    XClient& operator=(const XClient&) = delete;

    xcb_atom_t Atom(const std::string& name) const
    {
        return Own(xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, uint16_t(name.size()), name.c_str()), nullptr))->atom;
    }
    std::vector<uint32_t> Property(xcb_window_t window, const std::string& name) const
    {
        const auto reply = Own(xcb_get_property_reply(c, xcb_get_property(c, 0, window, Atom(name), XCB_ATOM_ANY, 0, 1000), nullptr));
        if (!reply || reply->format != 32) return {};
        const auto* const values = static_cast<const uint32_t*>(xcb_get_property_value(reply.get()));
        return { values, values + reply->value_len };
    }
    void SetProperty(xcb_window_t window, const std::string& name, xcb_atom_t type, const std::vector<uint32_t>& values) const
    {
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, window, Atom(name), type, 32, uint32_t(values.size()), values.data());
    }
    void Pointer(int x, int y) const
    {
        xcb_warp_pointer(c, XCB_NONE, root, 0, 0, 0, 0, int16_t(x), int16_t(y));
        Sync();
    }
    void Sync() const { Own(xcb_get_input_focus_reply(c, xcb_get_input_focus(c), nullptr)); }

    xcb_connection_t* const c;
    xcb_window_t root;
};

// Until the window manager is there. Without one no window has a title bar.
inline void WaitForManager()
{
    const XClient x;
    for (int i = 0; i < 3000; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(10)))
        if (!x.Property(x.root, "_NET_SUPPORTING_WM_CHECK").empty()) return;
    check::Fail(__FILE__, __LINE__, "the window manager does not start");
}

class XWindow {
public:
    struct Look {
        int x = 100, y = 100;
        Size size{ 400, 300 };
        std::string title = "DeskCam test window";
        std::vector<uint32_t> ownFrame{}; // _GTK_FRAME_EXTENTS: an app that draws its own bar and shadow.
        bool above = false;               // Not managed: it has no frame and lies over all the others.
        uint32_t plain = 0;               // This colour everywhere, instead of the pattern.
        std::string type{};               // _NET_WM_WINDOW_TYPE_...
    };

    explicit XWindow(const Look& look) : look_(look), id(xcb_generate_id(x.c))
    {
        const uint32_t background = look.plain ? look.plain : kRed << 16;
        // The server fills what is new with the background, and keeps the rest at the upper left.
        const uint32_t values[]{ background, XCB_GRAVITY_NORTH_WEST, look.above, XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY };
        xcb_create_window(x.c, XCB_COPY_FROM_PARENT, id, x.root, int16_t(look.x), int16_t(look.y), uint16_t(look.size.width),
                          uint16_t(look.size.height), 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, XCB_COPY_FROM_PARENT,
                          XCB_CW_BACK_PIXEL | XCB_CW_BIT_GRAVITY | XCB_CW_OVERRIDE_REDIRECT | XCB_CW_EVENT_MASK, values);
        xcb_change_property(x.c, XCB_PROP_MODE_REPLACE, id, x.Atom("_NET_WM_NAME"), x.Atom("UTF8_STRING"), 8,
                            uint32_t(look.title.size()), look.title.data());
        // Placed by the user, or the window manager looks for a place of its own. ICCCM, WM_NORMAL_HINTS.
        std::vector<uint32_t> hints(18);
        hints[0] = 1 | 2;
        x.SetProperty(id, "WM_NORMAL_HINTS", XCB_ATOM_WM_SIZE_HINTS, hints);
        if (!look.type.empty()) x.SetProperty(id, "_NET_WM_WINDOW_TYPE", XCB_ATOM_ATOM, { x.Atom("_NET_WM_WINDOW_TYPE_" + look.type) });
        if (!look.ownFrame.empty()) {
            x.SetProperty(id, "_GTK_FRAME_EXTENTS", XCB_ATOM_CARDINAL, look.ownFrame);
            x.SetProperty(id, "_MOTIF_WM_HINTS", x.Atom("_MOTIF_WM_HINTS"), { 2, 0, 0, 0, 0 }); // No bar, please.
        }
        gc_ = xcb_generate_id(x.c);
        xcb_create_gc(x.c, gc_, id, 0, nullptr);
        xcb_map_window(x.c, id);
        x.Sync();
        thread_ = std::thread([this] { Run(); });
        for (int i = 0; i < 3000 && !drawn; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(drawn);
    }
    ~XWindow() { Close(); }

    void Close()
    {
        if (!thread_.joinable()) return;
        over_ = true;
        thread_.join();
        xcb_destroy_window(x.c, id);
        x.Sync();
        // Until the window manager has forgotten it. The next window can get the same number, and what the window
        // manager still does to this one would then happen to that one: it was moved here, and hidden.
        for (int i = 0; i < 3000; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(10))) {
            const auto known = x.Property(x.root, "_NET_CLIENT_LIST");
            if (std::find(known.begin(), known.end(), id) == known.end()) return;
        }
    }
    void Move(int left, int top, Size size)
    {
        const uint32_t values[]{ uint32_t(left), uint32_t(top), size.width, size.height };
        xcb_configure_window(x.c, id, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, values);
        x.Sync();
    }
    void Minimise()
    {
        xcb_client_message_event_t event{};
        event.response_type = XCB_CLIENT_MESSAGE;
        event.format = 32;
        event.window = id;
        event.type = x.Atom("WM_CHANGE_STATE");
        event.data.data32[0] = 3; // IconicState
        xcb_send_event(x.c, 0, x.root, XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT,
                       reinterpret_cast<const char*>(&event));
        x.Sync();
    }
    void Restore()
    {
        xcb_map_window(x.c, id);
        x.Sync();
    }
    bool Mapped() const
    {
        return Own(xcb_get_window_attributes_reply(x.c, xcb_get_window_attributes(x.c, id), nullptr))->map_state == XCB_MAP_STATE_VIEWABLE;
    }
    // Where its content is on the screen.
    std::pair<int, int> Place() const
    {
        const auto reply = Own(xcb_translate_coordinates_reply(x.c, xcb_translate_coordinates(x.c, id, x.root, 0, 0), nullptr));
        return { reply->dst_x, reply->dst_y };
    }
    // Left, right, top and bottom, as the window manager says.
    std::vector<uint32_t> Bar() const { return x.Property(id, "_NET_FRAME_EXTENTS"); }

private:
    const Look look_;

public:
    const XClient x;
    const xcb_window_t id;
    std::atomic<bool> drawn = false;

private:
    void Run()
    {
        while (!over_) {
            std::unique_ptr<xcb_generic_event_t, Freed<xcb_generic_event_t>> event(xcb_poll_for_event(x.c));
            if (!event) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            if ((event->response_type & 127) != XCB_EXPOSE) continue;
            const auto& e = reinterpret_cast<const xcb_expose_event_t&>(*event);
            Draw(e.x, e.y, e.width, e.height);
            if (!e.count) drawn = true;
        }
    }
    void Draw(uint32_t left, uint32_t top, uint32_t width, uint32_t height)
    {
        if (look_.plain) return; // The background is all.
        const uint32_t rows = 100; // At once, to stay below the largest request.
        for (uint32_t y = top; y < top + height; y += rows) {
            const uint32_t count = std::min(rows, top + height - y);
            std::vector<uint32_t> pixels(size_t(width) * count);
            for (uint32_t i = 0; i < pixels.size(); ++i) pixels[i] = PatternAt(left + i % width, y + i / width);
            for (uint32_t x0 = 0; x0 < width; x0 += 512) {
                const uint32_t part = std::min(512u, width - x0);
                std::vector<uint32_t> piece;
                for (uint32_t row = 0; row < count; ++row)
                    piece.insert(piece.end(), &pixels[size_t(row) * width + x0], &pixels[size_t(row) * width + x0] + part);
                xcb_put_image(x.c, XCB_IMAGE_FORMAT_Z_PIXMAP, id, gc_, uint16_t(part), uint16_t(count), int16_t(left + x0),
                              int16_t(y), 0, 24, uint32_t(piece.size() * 4), reinterpret_cast<const uint8_t*>(piece.data()));
            }
        }
        xcb_flush(x.c);
    }

    xcb_gcontext_t gc_ = 0;
    std::atomic<bool> over_ = false;
    std::thread thread_;
};

}
