// An installed camera as the source, from a made-up one: the list, the format, when it is on, and how it fails. Needs a
// running PipeWire (linux/tests/session.sh). A real device of the kernel: webcam_tests.cpp.
#include "../../tests/check.h"
#include "busy_wait.h"
#include "camera_source.h"
#include "made_up_webcam.h"

#include <QCoreApplication>
#include <chrono>
#include <cstring>

using namespace deskcam;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };
const std::string kNoPicture = "The camera gives no picture. Choose another source.";
const std::string kUnplugged = "The camera was unplugged. Choose another source.";

template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    for (const auto end = Clock::now() + time; !done();) {
        if (Clock::now() > end) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return true;
}
void Wait(std::chrono::milliseconds time) { Within(time, [] { return false; }); }

struct Watcher {
    explicit Watcher(CameraSource::Times times = {}, Size size = k720) : source(size, times)
    {
        QObject::connect(&source, &CameraSource::failed, [this](const QString& why) { told.push_back(why.toStdString()); });
        QObject::connect(&source, &CameraSource::unplugged, [this](const QString& why) { told.push_back(why.toStdString()); });
    }

    std::string Names() const
    {
        QStringList names;
        for (const auto& camera : source.List()) names << camera.name;
        return names.join(QStringLiteral("; ")).toStdString();
    }
    bool Lists(const std::string& names)
    {
        return Within(kBusy, [&] { return Names() == names; });
    }
    // By its place in the list.
    void Choose(int at, std::shared_ptr<const Image> before = nullptr) { source.Choose(source.List().at(at).serial, std::move(before)); }

    // The brightness in the middle, 0 to 255, or -1 for no picture.
    int Middle() const
    {
        const auto image = source.Newest();
        return image ? image->bgra[(size_t(image->size.height / 2) * image->size.width + image->size.width / 2) * 4] : -1;
    }
    bool Shows(int grey)
    {
        return Within(kBusy, [&] { return std::abs(Middle() - grey) <= 3; });
    }

    CameraSource source;
    std::vector<std::string> told;
};

std::shared_ptr<const Image> Grey(uint8_t grey)
{
    auto image = std::make_shared<Image>();
    image->size = { 64, 36 };
    image->bgra = std::make_unique<uint8_t[]>(64 * 36 * 4);
    std::memset(image->bgra.get(), grey, 64 * 36 * 4);
    return image;
}
}

TEST(the_list_follows_what_is_plugged_in)
{
    Watcher w;
    CHECK(w.Lists(""));
    auto first = std::make_unique<MadeUpWebcam>(MadeUpWebcam::About{ "One" });
    CHECK(w.Lists("One"));
    MadeUpWebcam second({ "Two" });
    CHECK(w.Lists("One; Two"));
    first.reset();
    CHECK(w.Lists("Two"));
    CHECK(!second.On()); // Nobody asked for it.
    CHECK(w.told.empty());
}

TEST(cameras_with_the_same_name_can_be_told_apart)
{
    auto first = std::make_unique<MadeUpWebcam>();
    MadeUpWebcam second, third;
    Watcher w;
    CHECK(w.Lists("Made-up camera; Made-up camera (2); Made-up camera (3)"));
    w.Choose(1);
    first.reset();
    CHECK(w.Lists("Made-up camera; Made-up camera (2)"));
    CHECK_EQ(w.source.Line().toStdString(), std::string("Showing Made-up camera")); // The name that it has in the list.
    CHECK(w.told.empty());
}

TEST(our_own_camera_is_not_in_the_list)
{
    MadeUpWebcam ours({ "DeskCam (V4L2)" }), copy({ "DeskCam test copy (V4L2)" }), other({ "DeskCam Pro (V4L2)" });
    Watcher w;
    CHECK(w.Lists("DeskCam Pro (V4L2)"));
    Wait(300ms);
    CHECK_EQ(w.Names(), std::string("DeskCam Pro (V4L2)"));
}

TEST(our_own_camera_is_also_known_by_its_device)
{
    MadeUpWebcam ours({ "Another name", { MadeUpWebcam::Mode(CameraPixels::I420, k720) }, "/dev/video60" });
    MadeUpWebcam other({ "A camera", { MadeUpWebcam::Mode(CameraPixels::I420, k720) }, "/dev/video0" });
    std::atomic<int> asked = 0;
    const auto list = CameraList::Open([] {}, [&](const std::string& path) {
        ++asked;
        return path == "/dev/video60";
    });
    CHECK(list != nullptr);
    CHECK(Within(kBusy, [&] { return asked >= 2 && list->Now().size() == 1; }));
    CHECK_EQ(list->Now()[0].name, std::string("A camera"));
}

TEST(every_kind_of_picture_is_shown)
{
    for (const auto pixels : { CameraPixels::Yuy2, CameraPixels::Nv12, CameraPixels::I420, CameraPixels::Bgrx, CameraPixels::Mjpg }) {
        MadeUpWebcam camera({ "Made-up camera", { MadeUpWebcam::Mode(pixels, { 640, 360 }) } });
        camera.SetGrey(125);
        Watcher w;
        CHECK(w.Lists("Made-up camera"));
        w.source.SetNeeded(true);
        w.Choose(0);
        CHECK(w.Shows(127));
        CHECK(w.source.Newest()->size == (Size{ 640, 360 }));
        camera.SetGrey(235);
        CHECK(w.Shows(255));
        CHECK(w.told.empty());
    }
}

TEST(the_best_format_is_taken_and_changes_with_the_size)
{
    using enum CameraPixels;
    const auto mode = MadeUpWebcam::Mode;
    MadeUpWebcam camera({ "Made-up camera", { mode(Yuy2, k1080, 5), mode(Mjpg, k1080, 30), mode(Yuy2, k720, 10), mode(Mjpg, k720, 30),
                                             mode(Nv12, k720, 30), mode(Yuy2, { 640, 480 }, 30) } });
    Watcher w;
    CHECK(w.Lists("Made-up camera"));
    w.source.SetNeeded(true);
    w.Choose(0);
    CHECK(w.Shows(255));
    CHECK(camera.Now() == mode(Nv12, k720, 30));

    // While the format changes, the last picture stays.
    w.source.SetSize(k1080);
    CHECK(Within(kBusy, [&] {
        CHECK(w.Middle() >= 252);
        return w.source.Newest()->size == k1080;
    }));
    CHECK(camera.Now() == mode(Mjpg, k1080, 30));
    w.source.SetSize(k720);
    CHECK(Within(kBusy, [&] { return w.source.Newest() && w.source.Newest()->size == k720; }));
    CHECK(w.told.empty());
}

TEST(it_is_not_opened_again_when_its_format_stays)
{
    MadeUpWebcam camera;
    Watcher w;
    CHECK(w.Lists("Made-up camera"));
    w.source.SetNeeded(true);
    w.Choose(0);
    CHECK(w.Shows(255));
    const int starts = camera.Starts();
    w.source.SetSize(k1080);
    Wait(500ms);
    CHECK_EQ(camera.Starts(), starts);
}

TEST(it_is_on_only_while_somebody_needs_it)
{
    MadeUpWebcam camera;
    Watcher w;
    CHECK(w.Lists("Made-up camera"));
    w.Choose(0);
    Wait(500ms);
    CHECK(!camera.On());
    CHECK_EQ(camera.Starts(), 0);

    CHECK(check::OneOfThree([&] {
        w.source.SetNeeded(true);
        CHECK(w.Shows(255));
        const auto last = Clock::now();
        w.source.SetNeeded(false);
        CHECK(Within(kBusy, [&] { return !camera.On(); }));
        const auto took = Clock::now() - last;
        std::printf("      off after %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
        CHECK(took > 1s);
        return took < 3s;
    }));
    CHECK_EQ(w.Middle(), -1); // Nothing old for whoever comes next.
    CHECK_EQ(w.source.Line().toStdString(), std::string("Showing Made-up camera"));

    w.source.SetNeeded(true);
    CHECK(w.Shows(255));
    CHECK(w.told.empty());
}

TEST(an_app_that_comes_back_at_once_does_not_switch_it_off)
{
    MadeUpWebcam camera;
    Watcher w;
    CHECK(w.Lists("Made-up camera"));
    w.source.SetNeeded(true);
    w.Choose(0);
    CHECK(w.Shows(255));
    for (int i = 0; i < 3; ++i) {
        w.source.SetNeeded(false);
        Wait(300ms);
        w.source.SetNeeded(true);
    }
    Wait(2500ms);
    CHECK(camera.On());
    CHECK_EQ(camera.Starts(), 1);
}

// Switching off takes a moment, and an app can come at any point of it.
TEST(an_app_that_comes_while_it_is_switched_off_gets_its_picture)
{
    MadeUpWebcam camera;
    Watcher w({ .linger = 1ms });
    CHECK(w.Lists("Made-up camera"));
    w.source.SetNeeded(true);
    w.Choose(0);
    CHECK(w.Shows(255));
    for (int i = 0; i < 60; ++i) {
        w.source.SetNeeded(false);
        Wait(std::chrono::milliseconds(i % 20));
        w.source.SetNeeded(true);
        if (!w.Shows(255)) check::Fail(__FILE__, __LINE__, "no picture after " + std::to_string(i % 20) + " ms, time " + std::to_string(i));
    }
    CHECK(w.told.empty());
}

TEST(the_picture_of_before_stays_until_the_first_one)
{
    MadeUpWebcam first, second;
    second.SetSilent(true);
    second.SetGrey(125);
    Watcher w;
    CHECK(w.Lists("Made-up camera; Made-up camera (2)"));
    w.source.SetNeeded(true);
    first.SetSilent(true);
    w.Choose(0, Grey(50));
    Wait(300ms);
    CHECK_EQ(w.Middle(), 50);
    first.SetSilent(false);
    CHECK(w.Shows(255));

    w.Choose(1); // From one camera to the other.
    Wait(300ms);
    CHECK_EQ(w.Middle(), 255);
    second.SetSilent(false);
    CHECK(w.Shows(127));
    CHECK(Within(kBusy, [&] { return !first.On(); }));
}

TEST(unplugged_is_black_with_a_message_and_it_does_not_come_back)
{
    for (const bool needed : { true, false }) {
        auto camera = std::make_unique<MadeUpWebcam>();
        Watcher w;
        CHECK(w.Lists("Made-up camera"));
        w.source.SetNeeded(needed);
        w.Choose(0);
        if (needed) CHECK(w.Shows(255));
        camera.reset();
        CHECK(Within(kBusy, [&] { return !w.told.empty(); }));
        CHECK_EQ(w.told[0], kUnplugged);
        CHECK_EQ(w.Middle(), -1);
        CHECK(!w.source.Chosen());
        camera = std::make_unique<MadeUpWebcam>();
        CHECK(w.Lists("Made-up camera"));
        w.source.SetNeeded(false), w.source.SetNeeded(true);
        Wait(500ms);
        CHECK(!camera->On());
        CHECK_EQ(w.told.size(), size_t(1));
    }
}

TEST(no_picture_for_a_while_is_a_failure)
{
    const CameraSource::Times times{ .patience = 1000ms };
    MadeUpWebcam camera;
    camera.SetSilent(true);
    Watcher w(times);
    CHECK(w.Lists("Made-up camera"));
    w.source.SetNeeded(true);
    const auto start = Clock::now();
    w.Choose(0, Grey(50));
    CHECK(Within(kBusy, [&] { return !w.told.empty(); }));
    CHECK(Clock::now() - start >= 1s);
    CHECK_EQ(w.told[0], kNoPicture);
    CHECK_EQ(w.source.Line().toStdString(), kNoPicture);
    CHECK_EQ(w.Middle(), -1); // Black, and not what was shown before.
    CHECK(w.source.Chosen().has_value());
    CHECK(Within(kBusy, [&] { return !camera.On(); }));

    // Once more, without another message: it is the same trouble.
    w.source.Retry();
    CHECK(Within(kBusy, [&] { return camera.On(); }));
    Wait(1500ms);
    CHECK_EQ(w.told.size(), size_t(1));
    camera.SetSilent(false);
    w.source.SetNeeded(false), w.source.SetNeeded(true); // Another app opens DeskCam.
    CHECK(w.Shows(255));
    CHECK(Within(kBusy, [&] { return w.source.Line() == QStringLiteral("Showing Made-up camera"); }));

    camera.SetSilent(true); // In the middle of it.
    CHECK(Within(kBusy, [&] { return w.told.size() == 2; }));
    CHECK_EQ(w.Middle(), -1);
}

TEST(a_camera_that_breaks_gives_no_picture)
{
    MadeUpWebcam camera;
    Watcher w;
    CHECK(w.Lists("Made-up camera"));
    w.source.SetNeeded(true);
    w.Choose(0);
    CHECK(w.Shows(255));
    camera.Break(); // PipeWire does not always pass that on. The pictures stop all the same.
    CHECK(Within(kBusy, [&] { return !w.told.empty(); }));
    CHECK_EQ(w.told[0], kNoPicture);
    CHECK_EQ(w.Middle(), -1);
}

TEST(a_camera_without_a_format_for_us_gives_no_picture)
{
    MadeUpWebcam camera({ "Made-up camera", { { CameraPixels::Yuy2, { {}, 30, false }, 30, 1 } } });
    Watcher w;
    CHECK(w.Lists("Made-up camera"));
    w.source.SetNeeded(true);
    w.Choose(0);
    CHECK(Within(kBusy, [&] { return !w.told.empty(); }));
    CHECK_EQ(w.told[0], kNoPicture);
}

TEST(another_source_ends_it)
{
    MadeUpWebcam camera;
    Watcher w({ .linger = 2 * kBusy }); // Not because nobody needs it.
    CHECK(w.Lists("Made-up camera"));
    w.source.SetNeeded(true);
    w.Choose(0);
    CHECK(w.Shows(255));
    w.source.Stop();
    CHECK_EQ(w.Middle(), -1);
    CHECK(Within(kBusy, [&] { return !camera.On(); }));
    CHECK(w.source.Line().isEmpty());
    w.Choose(0); // And at once again, before anything of it was there.
    w.source.Stop();
    w.Choose(0);
    CHECK(w.Shows(255));
    CHECK(w.told.empty());
}

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    return check::RunAll(argc > 1 ? argv[1] : "");
}
