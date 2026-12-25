// Windows and monitors of a real X server with a real window manager, which nobody sees. Needs linux/tests/x11.sh.
#include "busy_wait.h"
#include "x11_capture.h"
#include "x11_window.h"

#include <QCoreApplication>
#include <algorithm>
#include <functional>
#include <unistd.h>
#include <xcb/composite.h>
#include <xcb/randr.h>
#include <xcb/shape.h>

using namespace deskcam;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    for (const auto end = Clock::now() + time; !done(); std::this_thread::sleep_for(2ms)) {
        if (Clock::now() > end) return false;
        QCoreApplication::processEvents();
    }
    return true;
}
void Wait(std::chrono::milliseconds time) { Within(time, [] { return false; }); }

std::string Words(uint32_t pixel)
{
    char words[8];
    std::snprintf(words, sizeof(words), "%06x", pixel);
    return words;
}

// Empty when every pixel is the pattern of a window of this size, else the first that is not.
std::string Unlike(const Image& image, Size size)
{
    if (!(image.size == size)) return "it is " + std::to_string(image.size.width) + "x" + std::to_string(image.size.height);
    for (uint32_t y = 0; y < size.height; ++y)
        for (uint32_t x = 0; x < size.width; ++x)
            if (PixelOf(image, x, y) != PatternAt(x, y))
                return std::to_string(x) + "," + std::to_string(y) + " is " + Words(PixelOf(image, x, y));
    return {};
}

struct Watcher {
    explicit Watcher(const X11Target& target, bool hide = true)
    {
        std::string problem;
        capture = X11Capture::Open(target, hide, problem);
        if (!capture) throw std::runtime_error(problem);
        QObject::connect(capture.get(), &X11Capture::ended, capture.get(), [this] { ++ends; });
    }
    explicit Watcher(const XWindow& window, bool hide = true) : Watcher(X11Target{ true, window.id, {} }, hide) {}

    void Expect(const std::function<std::string(const Image&)>& wrong, int line) const
    {
        std::string got = "nothing";
        if (!Within(kBusy, [&] {
                const auto image = capture->Newest();
                if (image) got = wrong(*image);
                return image && got.empty();
            }))
            check::Fail(__FILE__, line, got);
    }
    void ExpectWindow(Size size, int line) const
    {
        Expect([size](const Image& image) { return Unlike(image, size); }, line);
    }

    // The newest picture, when no other has come for a while.
    std::shared_ptr<const Image> Settled() const
    {
        auto last = capture->Newest();
        auto since = Clock::now();
        CHECK(Within(kBusy, [&] {
            if (auto now = capture->Newest(); now != last) last = std::move(now), since = Clock::now();
            return Clock::now() - since >= 200ms;
        }));
        return last;
    }

    std::unique_ptr<X11Capture> capture;
    int ends = 0;
};

XWindow Cover() { return XWindow({ .x = 0, .y = 0, .size = { 900, 900 }, .above = true, .plain = 0xff0000 }); }

const X11Target* Find(const std::vector<X11Target>& all, const std::string& label)
{
    for (const auto& target : all)
        if (target.label == label) return &target;
    return nullptr;
}

// A monitor that is a part of the screen.
struct Monitor {
    Monitor(const XClient& client, const std::string& name, int16_t left, uint16_t width) : x(client), atom(x.Atom(name))
    {
        Set(left, width);
    }
    ~Monitor() { Remove(); }
    void Set(int16_t left, uint16_t width) const
    {
        xcb_randr_monitor_info_t monitor{ atom, left == 0, 0, 0, left, 100, width, 500, 300, 200 };
        // The X server does not change one that is there. It is made anew, and nobody sees it missing in between.
        xcb_grab_server(x.c);
        xcb_randr_delete_monitor(x.c, x.root, atom);
        xcb_randr_set_monitor(x.c, x.root, &monitor);
        xcb_ungrab_server(x.c);
        x.Sync();
    }
    void Remove() const
    {
        xcb_randr_delete_monitor(x.c, x.root, atom);
        x.Sync();
    }
    const XClient& x;
    const xcb_atom_t atom;
};
}

// Only one program can put the windows of the screen together, so a second one is refused.
TEST(the_window_manager_has_a_compositor_when_it_should)
{
    const char* const wanted = std::getenv("DESKCAM_COMPOSITOR");
    CHECK(wanted);
    const XClient x;
    const auto error = Own(xcb_request_check(x.c, xcb_composite_redirect_subwindows_checked(x.c, x.root, XCB_COMPOSITE_REDIRECT_MANUAL)));
    CHECK_EQ(error ? "on" : "off", std::string(wanted));
}

// Try it, step 1.
TEST(a_covered_window_is_complete_without_its_bar)
{
    XWindow window({});
    CHECK(window.Bar().size() == 4 && window.Bar()[2] > 5); // It has a title bar at all.
    XWindow cover = Cover();
    Watcher watcher(window);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
}

// What is over a window must not be seen, not even in the first picture.
TEST(no_picture_shows_what_covers_the_window)
{
    XWindow window({});
    XWindow cover = Cover();
    Watcher watcher(window);
    CHECK(Within(kBusy, [&] { return watcher.capture->Newest() != nullptr; }));
    CHECK_EQ(Unlike(*watcher.capture->Newest(), { 400, 300 }), std::string());
}

// Step 2.
TEST(with_the_bar_it_is_there)
{
    XWindow window({});
    const auto bar = window.Bar();
    const Size whole{ 400 + bar[0] + bar[1], 300 + bar[2] + bar[3] };
    const auto middleOfBar = [&] {
        const auto [left, top] = window.Place();
        const auto row = Own(xcb_get_image_reply(window.x.c, xcb_get_image(window.x.c, XCB_IMAGE_FORMAT_Z_PIXMAP, window.x.root,
            int16_t(left - int(bar[0])), int16_t(top - int(bar[2]) + int(bar[2] / 2)), uint16_t(whole.width), 1, ~0u), nullptr));
        CHECK(row);
        std::vector<uint32_t> pixels(whole.width);
        std::memcpy(pixels.data(), xcb_get_image_data(row.get()), pixels.size() * 4);
        for (uint32_t& pixel : pixels) pixel &= 0xffffff;
        return pixels;
    };
    // The window manager has drawn it: there is more than one colour, the title at least, and it stays as it is.
    auto seen = middleOfBar();
    auto since = Clock::now();
    CHECK(Within(kBusy, [&] {
        if (auto now = middleOfBar(); now != seen) seen = std::move(now), since = Clock::now();
        const bool drawn = std::any_of(seen.begin(), seen.end(), [&](uint32_t pixel) { return pixel != seen[seen.size() / 4]; });
        return drawn && Clock::now() - since >= 300ms;
    }));
    XWindow cover = Cover();
    Watcher watcher(window, false);
    const auto wrong = [&](const Image& image) -> std::string {
        if (!(image.size == whole)) return "it is " + std::to_string(image.size.width) + "x" + std::to_string(image.size.height);
        for (uint32_t y = 0; y < whole.height; ++y)
            for (uint32_t x = 0; x < whole.width; ++x) {
                const bool in = x >= bar[0] && x < bar[0] + 400 && y >= bar[2] && y < bar[2] + 300;
                const uint32_t pixel = PixelOf(image, x, y);
                if (in ? pixel != PatternAt(x - bar[0], y - bar[2]) : pixel == 0xff0000)
                    return std::to_string(x) + "," + std::to_string(y) + " is " + Words(pixel);
            }
        // The bar is as it is on the screen, before the window was covered.
        for (uint32_t x = 0; x < whole.width; ++x)
            if (PixelOf(image, x, bar[2] / 2) != seen[x]) return "the bar is " + Words(PixelOf(image, x, bar[2] / 2)) + " and not " + Words(seen[x]);
        return {};
    };
    watcher.Expect(wrong, __LINE__);
    watcher.capture->SetHideTitleBar(true);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
    watcher.capture->SetHideTitleBar(false);
    watcher.Expect(wrong, __LINE__);
}

// Step 3. The window also moves, as when it is pulled by its upper left corner.
TEST(no_picture_has_a_bar_while_the_window_is_resized)
{
    XWindow window({});
    Watcher watcher(window);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
    std::shared_ptr<const Image> last;
    int pictures = 0, sizes = 0;
    Size size;
    const auto start = Clock::now();
    for (int step = 0; Clock::now() - start < 10s; ++step) {
        const uint32_t by = uint32_t(step % 60 < 30 ? step % 60 : 60 - step % 60) * 11;
        window.Move(400 - int(by), 400 - int(by), { 250 + by, 200 + by });
        for (int i = 0; i < 7; ++i) {
            std::this_thread::sleep_for(1ms);
            const auto image = watcher.capture->Newest();
            CHECK(image);
            if (image == last) continue;
            last = image;
            ++pictures;
            sizes += !(image->size == size);
            size = image->size;
            for (uint32_t y = 0; y < size.height; ++y)
                for (uint32_t x = 0; x < size.width; ++x) {
                    const uint32_t pixel = PixelOf(*image, x, y);
                    // The app may not have drawn yet what is new. That is its background, and never a frame.
                    if (pixel != PatternAt(x, y) && pixel != kRed << 16)
                        check::Fail(__FILE__, __LINE__, "picture " + std::to_string(pictures) + ", " + std::to_string(size.width) + "x"
                            + std::to_string(size.height) + ": " + std::to_string(x) + "," + std::to_string(y) + " is " + Words(pixel));
                }
        }
    }
    std::printf("      %d pictures, another size %d times\n", pictures, sizes);
    CHECK(pictures > 200 && sizes > 150);
    window.Move(300, 300, { 333, 222 });
    watcher.ExpectWindow({ 333, 222 }, __LINE__);
}

TEST(the_shadow_of_an_app_that_draws_its_own_bar_is_cut)
{
    XWindow window({ .ownFrame = { 20, 21, 22, 23 } });
    for (const bool hide : { true, false }) {
        Watcher watcher(window, hide);
        watcher.Expect([](const Image& image) -> std::string {
            if (!(image.size == Size{ 400 - 41, 300 - 45 })) return "it is " + std::to_string(image.size.width) + "x" + std::to_string(image.size.height);
            const bool right = PixelOf(image, 0, 0) == PatternAt(20, 22) && PixelOf(image, 358, 254) == PatternAt(378, 276);
            return right ? "" : "its corner is " + Words(PixelOf(image, 0, 0));
        }, __LINE__);
    }
    Watcher watcher(window);
    window.x.SetProperty(window.id, "_GTK_FRAME_EXTENTS", XCB_ATOM_CARDINAL, { 0, 0, 0, 0 }); // As when it is maximised.
    window.x.Sync();
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
    window.x.SetProperty(window.id, "_GTK_FRAME_EXTENTS", XCB_ATOM_CARDINAL, { 4000000000, 4000000000, 4000000000, 5 }); // Nonsense.
    window.Move(100, 100, { 380, 280 });
    watcher.ExpectWindow({ 380, 280 }, __LINE__);
}

TEST(what_is_outside_of_the_shape_of_a_window_is_black)
{
    XWindow window({ .above = true });
    const xcb_rectangle_t shape{ 10, 20, 100, 50 };
    xcb_shape_rectangles(window.x.c, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_BOUNDING, 0, window.id, 0, 0, 1, &shape);
    window.x.Sync();
    Watcher watcher(window);
    const auto cut = [](const Image& image) -> std::string {
        for (uint32_t y = 0; y < 300; ++y)
            for (uint32_t x = 0; x < 400; ++x) {
                const bool in = x >= 10 && x < 110 && y >= 20 && y < 70;
                if (PixelOf(image, x, y) != (in ? PatternAt(x, y) : 0)) return std::to_string(x) + "," + std::to_string(y) + " is " + Words(PixelOf(image, x, y));
            }
        return {};
    };
    watcher.Expect(cut, __LINE__);
    xcb_shape_mask(window.x.c, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_BOUNDING, window.id, 0, 0, XCB_NONE);
    window.x.Sync();
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
}

TEST(a_minimised_window_keeps_its_last_picture)
{
    XWindow window({});
    Watcher watcher(window);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
    window.Minimise();
    CHECK(Within(kBusy, [&] { return !window.Mapped(); }));
    Wait(300ms);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
    CHECK_EQ(watcher.ends, 0);
    window.Restore();
    CHECK(Within(kBusy, [&] { return window.Mapped(); }));
    window.Move(100, 100, { 420, 310 });
    watcher.ExpectWindow({ 420, 310 }, __LINE__);
}

TEST(a_window_that_is_minimised_when_it_is_picked_comes_when_it_is_back)
{
    XWindow window({});
    window.Minimise();
    CHECK(Within(kBusy, [&] { return !window.Mapped(); }));
    CHECK(Find(ListX11Targets(), "DeskCam test window"));
    Watcher watcher(window);
    Wait(400ms);
    CHECK(!watcher.capture->Newest());
    CHECK(!watcher.capture->Ended());
    window.Restore();
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
}

TEST(a_closed_window_ends_once_also_while_nobody_looks)
{
    for (const bool active : { true, false }) {
        XWindow window({});
        Watcher watcher(window);
        watcher.ExpectWindow({ 400, 300 }, __LINE__);
        watcher.capture->SetActive(active);
        window.Close();
        CHECK(Within(kBusy, [&] { return watcher.ends == 1; }));
        CHECK(watcher.capture->Ended());
        CHECK(!watcher.capture->Newest());
        Wait(100ms);
        CHECK_EQ(watcher.ends, 1);
    }
}

TEST(a_window_that_is_gone_already_does_not_open)
{
    std::string problem;
    CHECK(!X11Capture::Open({ true, 0x7654321, {} }, true, problem));
    CHECK_EQ(problem, std::string("The window was closed. Choose another source."));
    CHECK(!X11Capture::Open({ false, 0x7654321, {} }, true, problem));
    CHECK_EQ(problem, std::string("The monitor is gone. Choose another source."));
}

TEST(while_nobody_looks_no_picture_is_made)
{
    XWindow window({});
    Watcher watcher(window);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
    watcher.capture->SetActive(false);
    const auto before = watcher.Settled();
    window.Move(100, 100, { 300, 200 });
    Wait(300ms);
    CHECK(watcher.capture->Newest() == before);
    watcher.capture->SetActive(true);
    watcher.ExpectWindow({ 300, 200 }, __LINE__);
}

TEST(a_still_window_gives_the_same_picture_and_not_a_copy)
{
    XWindow window({});
    window.x.Pointer(1500, 900);
    Watcher watcher(window);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
    const auto before = watcher.Settled(); // Which 6 copies would not be.

    // But after a pause it is another one, so that nobody takes the old one for new, or waits forever.
    watcher.capture->SetActive(false);
    Wait(100ms);
    CHECK(watcher.capture->Newest() == before);
    watcher.capture->SetActive(true);
    CHECK(Within(kBusy, [&] { return watcher.capture->Newest() != before; }));
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
}

TEST(the_pointer_is_in_the_picture_only_over_the_window_itself)
{
    XWindow window({});
    window.x.Pointer(1500, 900);
    Watcher watcher(window);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
    const auto [left, top] = window.Place();
    window.x.Pointer(left + 200, top + 150);
    watcher.Expect([](const Image& image) -> std::string {
        int near = 0, far = 0;
        for (uint32_t y = 0; y < image.size.height; ++y)
            for (uint32_t x = 0; x < image.size.width; ++x)
                if (PixelOf(image, x, y) != PatternAt(x, y)) (x >= 170 && x < 230 && y >= 120 && y < 180 ? near : far)++;
        return near > 10 && !far ? "" : std::to_string(near) + " pixels of a pointer, and " + std::to_string(far) + " elsewhere";
    }, __LINE__);
    {
        XWindow cover = Cover();
        watcher.ExpectWindow({ 400, 300 }, __LINE__);
    }
    window.x.Pointer(1500, 900);
    watcher.ExpectWindow({ 400, 300 }, __LINE__);
}

TEST(the_list_has_monitors_first_and_only_windows_that_a_person_would_name)
{
    XWindow one({ .title = "Gr\xc3\xbc\xc3\x9f" "e" }), two({ .x = 600, .title = "Two" });
    XWindow panel({ .x = 0, .y = 0, .size = { 1600, 30 }, .title = "Panel", .type = "DOCK" });
    XWindow desktop({ .x = 0, .y = 0, .size = { 1600, 1000 }, .title = "Desktop", .type = "DESKTOP" });
    XWindow own({ .x = 600, .y = 500, .title = "Own" });
    own.x.SetProperty(own.id, "_NET_WM_PID", XCB_ATOM_CARDINAL, { uint32_t(getpid()) });
    own.x.Sync();
    XWindow nameless({ .x = 300, .y = 500, .title = "" });
    std::string got;
    CHECK(Within(kBusy, [&] {
        got.clear();
        for (const auto& target : ListX11Targets()) got += (target.window ? "window " : "monitor ") + target.label + "; ";
        return got == "monitor Monitor screen  (1600 x 1000); window Gr\xc3\xbc\xc3\x9f" "e; window Two; ";
    }) || (std::printf("      %s\n", got.c_str()), false));
}

TEST(a_monitor_is_its_part_of_the_screen_with_the_pointer)
{
    const XClient x;
    x.Pointer(1500, 900);
    // The first takes the place of the automatic one, which is the whole screen.
    Monitor left(x, "Left", 0, 700), right(x, "Right", 700, 800);
    const auto all = ListX11Targets();
    CHECK(Find(all, "Monitor Left  (700 x 500, main)"));
    const X11Target* const target = Find(all, "Monitor Right  (800 x 500)");
    CHECK(target && !target->window);
    XWindow cover({ .x = 800, .y = 300, .size = { 100, 100 }, .above = true });
    Watcher watcher(*target);
    const auto wrong = [](uint32_t atX, Size size) {
        return [=](const Image& image) -> std::string {
            if (!(image.size == size)) return "it is " + std::to_string(image.size.width) + "x" + std::to_string(image.size.height);
            for (uint32_t y = 0; y < 100; ++y)
                for (uint32_t x = 0; x < 100; ++x)
                    if (PixelOf(image, atX + x, 200 + y) != PatternAt(x, y)) return "it is not there";
            return PixelOf(image, atX - 1, 200) == PatternAt(0, 0) ? "it is one too far" : "";
        };
    };
    watcher.Expect(wrong(100, { 800, 500 }), __LINE__);
    const auto before = watcher.capture->Newest();
    x.Pointer(1100, 500);
    watcher.Expect([&](const Image& image) -> std::string {
        int other = 0;
        for (uint32_t y = 380; y < 440; ++y)
            for (uint32_t x = 380; x < 440; ++x) other += PixelOf(image, x, y) != PixelOf(*before, x, y);
        return other > 10 ? "" : "no pointer";
    }, __LINE__);
    x.Pointer(1500, 900);
    right.Set(750, 600);
    watcher.Expect(wrong(50, { 600, 500 }), __LINE__);
    CHECK_EQ(watcher.ends, 0);
    right.Remove();
    CHECK(Within(kBusy, [&] { return watcher.ends == 1; }));
    CHECK(!watcher.capture->Newest());
}

TEST(it_makes_30_pictures_a_second)
{
    XWindow window({ .size = { 1280, 720 } });
    Watcher watcher(window);
    watcher.ExpectWindow({ 1280, 720 }, __LINE__);
    CHECK(check::OneOfThree([&] {
        int pictures = 0;
        std::shared_ptr<const Image> last;
        const auto start = Clock::now();
        for (int step = 0; Clock::now() - start < 2s; ++step) {
            window.x.Pointer(200 + step % 500, 300); // Another picture every time.
            const auto image = watcher.capture->Newest();
            pictures += image != last;
            last = image;
            std::this_thread::sleep_for(3ms);
        }
        std::printf("      %d pictures in 2 s\n", pictures);
        return pictures >= 58 && pictures <= 62;
    }));
}

// A window can go between any two calls.
TEST(windows_that_come_and_go_break_nothing)
{
    for (int i = 0; i < 40; ++i) {
        XWindow window({});
        std::string problem;
        const auto target = X11Target{ true, window.id, {} };
        std::thread closing([&] {
            std::this_thread::sleep_for(std::chrono::microseconds(i * 150));
            window.Close();
        });
        const auto capture = X11Capture::Open(target, i % 2, problem);
        const auto all = ListX11Targets();
        closing.join();
        CHECK(capture ? Within(kBusy, [&] { return capture->Ended(); }) : !problem.empty());
    }
}

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    WaitForManager();
    return check::RunAll(argc > 1 ? argv[1] : "");
}
