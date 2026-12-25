// A real window on a real GNOME, picked in its own dialog and read from the camera as a call app reads it. Runs in the
// virtual machine of `bun run linux:e2e`, inside of gnome/session.sh.
//   gnome_tests <folder of window.js and dialog.js> [part of a name]
#include "../../tests/check.h"
#include "call_app.h"
#include "composer.h"
#include "frame_clock.h"
#include "loopback.h"
#include "screen_source.h"

#include <QCoreApplication>
#include <QProcess>
#include <algorithm>
#include <atomic>
#include <thread>

using namespace deskcam;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
QString folder;
const QString kTitle = QStringLiteral("DeskCam test window");
const char* const kGone = "ended: The window was closed or is no longer shared. Choose another source.;";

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

struct Bgr {
    int b, g, r;
};
constexpr Bgr kRed{ 0, 0, 255 }, kBlue{ 255, 0, 0 }, kGreen{ 0, 255, 0 }, kWhite{ 255, 255, 255 };

struct TestWindow {
    explicit TestWindow(Size size, const QString& title = kTitle)
    {
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        process.start(QStringLiteral("gjs"), { folder + QStringLiteral("/window.js"), title,
                                               QString::number(size.width), QString::number(size.height) });
        if (!Within(10s, [&] { return process.canReadLine(); })) throw std::runtime_error("the test window does not open");
    }
    ~TestWindow() { Close(); }

    void Tell(const QString& what) { process.write(what.toUtf8() + '\n'); }
    void Close()
    {
        if (process.state() == QProcess::NotRunning) return;
        Tell(QStringLiteral("close"));
        if (!Within(5s, [&] { return process.state() == QProcess::NotRunning; })) process.kill();
    }

    QProcess process;
};

// What the engine of the app will do: it holds the camera, and gives it the newest picture 30 times a second.
struct App {
    App()
    {
        QObject::connect(&source, &ScreenSource::shown, [this] { said += "shown;"; });
        QObject::connect(&source, &ScreenSource::cancelled, [this] { said += "cancelled;"; });
        QObject::connect(&source, &ScreenSource::failed, [this](const QString& why) { said += "failed: " + why.toStdString() + ";"; });
        QObject::connect(&source, &ScreenSource::ended, [this](const QString& why) { said += "ended: " + why.toStdString() + ";"; });
        source.SetNeeded(true);
        std::string problem;
        camera = Loopback::Open(Camera(), { 1280, 720 }, problem);
        if (!camera) throw std::runtime_error(problem);
        writer = std::thread([this] {
            Composer composer({ 1280, 720 });
            FrameClock clock(Clock::now());
            while (!over) {
                const auto image = source.Newest();
                camera->Write(composer.Compose(image ? image->View() : Picture{}));
                std::this_thread::sleep_until(clock.Next(Clock::now()));
            }
        });
    }
    ~App()
    {
        over = true;
        writer.join();
    }

    // Opens the dialog and answers it as a user does. Gives what DeskCam said then.
    std::string Choose(const QStringList& answer)
    {
        said.clear();
        source.Choose();
        QProcess user;
        user.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        user.start(QStringLiteral("gjs"), QStringList{ folder + QStringLiteral("/dialog.js") } + answer);
        if (!Within(20s, [&] { return user.state() == QProcess::NotRunning && !said.empty(); }) || user.exitCode())
            throw std::runtime_error("the dialog was not answered, and DeskCam said: " + said);
        question = user.readAllStandardOutput().trimmed().toStdString();
        return std::exchange(said, {});
    }

    std::string ChooseWindow(const QString& title = kTitle) { return Choose({ QStringLiteral("window"), title }); }

    Size Now() const
    {
        const auto image = source.Newest();
        return image ? image->size : Size{};
    }

    std::string said, question;
    ScreenSource source;
    std::unique_ptr<Loopback> camera;
    std::atomic<bool> over = false;
    std::thread writer;
};

bool Is(const Image& image, uint32_t x, uint32_t y, Bgr want)
{
    const uint8_t* p = &image.bgra[(size_t(y) * image.size.width + x) * 4];
    return std::abs(p[0] - want.b) <= 1 && std::abs(p[1] - want.g) <= 1 && std::abs(p[2] - want.r) <= 1;
}

// Red above and `below` underneath, up to every edge. Only the corners are left out, which are round. Says what is
// wrong, or nothing.
std::string Wrong(const Image& image, Bgr below)
{
    constexpr uint32_t corner = 24, bar = 40; // The title bar is at least this high.
    const auto [width, height] = image.size;
    const auto at = [&](uint32_t x, uint32_t y) {
        const uint8_t* p = &image.bgra[(size_t(y) * width + x) * 4];
        return std::to_string(x) + "," + std::to_string(y) + " of " + std::to_string(width) + "x" + std::to_string(height)
            + " is " + std::to_string(p[0]) + " " + std::to_string(p[1]) + " " + std::to_string(p[2]) + " " + std::to_string(p[3]);
    };
    if (width < 2 * corner || height < 2 * bar + corner) return "too small";
    for (uint32_t x = corner; x < width - corner; ++x) {
        if (!Is(image, x, 0, kRed)) return at(x, 0);
        if (!Is(image, x, height - 1, below)) return at(x, height - 1);
    }
    for (uint32_t y = corner; y < height - corner; ++y)
        for (const uint32_t x : { 0u, width - 1 })
            if (!Is(image, x, y, y < bar ? kRed : below) && (y < bar || y > bar + 30 || !Is(image, x, y, kRed))) return at(x, y);
    return {};
}

// Where an edge shows something else than the red and blue of the window, such as its shadow. Nothing else is asked
// for: while the size changes, GNOME draws the window a little stretched.
std::string Strip(const Image& image)
{
    constexpr uint32_t corner = 24;
    const auto [width, height] = image.size;
    const auto of = [&](uint32_t x, uint32_t y) {
        const uint8_t* p = &image.bgra[(size_t(y) * width + x) * 4];
        return p[1] <= 1 && p[0] + p[2] >= 250 && p[3] == 255;
    };
    for (uint32_t x = corner; x + corner < width; ++x)
        for (const uint32_t y : { 0u, height - 1 })
            if (!of(x, y)) return std::to_string(x) + "," + std::to_string(y);
    for (uint32_t y = corner; y + corner < height; ++y)
        for (const uint32_t x : { 0u, width - 1 })
            if (!of(x, y)) return std::to_string(x) + "," + std::to_string(y);
    return {};
}

// Waits until the picture has this size and is right.
void Expect(const App& app, Size size, Bgr below, int line)
{
    std::string wrong = "nothing";
    if (!Within(5s, [&] {
            const auto image = app.source.Newest();
            if (!image) return false;
            wrong = image->size == size ? Wrong(*image, below)
                                        : "a size of " + std::to_string(image->size.width) + "x" + std::to_string(image->size.height);
            return wrong.empty();
        }))
        check::Fail(__FILE__, line, "got " + wrong);
}

struct Yuv {
    int y, u, v;
};
constexpr Yuv kRedYuv{ 63, 102, 240 }, kBlueYuv{ 32, 240, 118 }, kGreenYuv{ 173, 42, 26 }, kBlackYuv{ 16, 128, 128 };

bool Near(const std::vector<uint8_t>& i420, uint32_t x, uint32_t y, Yuv want)
{
    const size_t luma = 1280 * 720, at = size_t(y / 2) * 640 + x / 2;
    return std::abs(i420[size_t(y) * 1280 + x] - want.y) <= 2 && std::abs(i420[luma + at] - want.u) <= 2
        && std::abs(i420[luma * 5 / 4 + at] - want.v) <= 2;
}

// Reads the camera until every pixel on the edge of `place` is red above and `below` underneath, and black outside.
void ExpectCamera(Reader& reader, Rect place, Yuv below, int line)
{
    std::vector<uint8_t> picture;
    std::string wrong;
    const auto check = [&](uint32_t x, uint32_t y, Yuv want) {
        if (wrong.empty() && !Near(picture, x, y, want)) wrong = std::to_string(x) + "," + std::to_string(y);
    };
    for (int i = 0; i < 90; ++i) {
        CHECK(reader.Next(&picture));
        wrong.clear();
        const uint32_t right = place.x + place.width - 1, bottom = place.y + place.height - 1;
        const uint32_t corner = place.height / 8; // Round corners, and the end of the title bar.
        for (uint32_t x = place.x + corner; x < right - corner; ++x) check(x, place.y, kRedYuv), check(x, bottom, below);
        for (uint32_t y = place.y + place.height / 3; y < bottom - corner; ++y) check(place.x, y, below), check(right, y, below);
        for (uint32_t y = 0; y < 720; ++y) {
            if (place.x) check(place.x - 1, y, kBlackYuv);
            if (right < 1279) check(right + 1, y, kBlackYuv);
        }
        if (wrong.empty()) return;
    }
    check::Fail(__FILE__, line, "the camera is wrong at " + wrong);
}
}

TEST(a_window_fills_the_picture_without_its_shadow)
{
    TestWindow window({ 640, 360 });
    App app;
    Reader reader;
    CHECK(reader.Next()->Black());
    CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
    std::printf("      the dialog says: %s\n", app.question.c_str());
    Expect(app, { 640, 360 }, kBlue, __LINE__);
    ExpectCamera(reader, { 0, 0, 1280, 720 }, kBlueYuv, __LINE__); // Not one black line.
}

TEST(the_picture_follows_the_window)
{
    TestWindow window({ 640, 360 });
    App app;
    Reader reader;
    CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
    for (const Size size : { Size{ 960, 540 }, { 500, 700 }, { 1001, 401 }, { 640, 360 } }) {
        window.Tell(QStringLiteral("size %1 %2").arg(size.width).arg(size.height));
        Expect(app, size, kBlue, __LINE__);
        ExpectCamera(reader, FitRect(size, { 1280, 720 }), kBlueYuv, __LINE__);
    }

    // And while it changes: no picture with a strip of shadow, or with less than the window.
    std::shared_ptr<const Image> before;
    int pictures = 0, sizes = 0;
    Size last;
    for (uint32_t i = 0; i < 60; ++i) {
        window.Tell(QStringLiteral("size %1 %2").arg(500 + i * 7).arg(400 + i * 5));
        for (const auto end = Clock::now() + 33ms; Clock::now() < end; Wait(1ms)) {
            const auto image = app.source.Newest();
            if (image == before) continue;
            before = image;
            CHECK(image);
            CHECK_EQ(Strip(*image), std::string());
            ++pictures, sizes += !(image->size == last);
            last = image->size;
        }
    }
    Expect(app, { 500 + 59 * 7, 400 + 59 * 5 }, kBlue, __LINE__);
    std::printf("      %d pictures of %d sizes while it was resized\n", pictures, sizes);
    CHECK(sizes >= 20);
    CHECK_EQ(app.said, std::string());
}

TEST(closing_the_window_is_black_with_a_message)
{
    TestWindow window({ 640, 360 });
    App app;
    Reader reader;
    CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
    ExpectCamera(reader, { 0, 0, 1280, 720 }, kBlueYuv, __LINE__);
    CHECK_EQ(app.said, std::string());
    window.Tell(QStringLiteral("close"));
    const auto closed = Clock::now();
    CHECK(Within(5s, [&] { return !app.said.empty(); }));
    std::printf("      the message came %lld ms after the window was told to close\n",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - closed).count()));
    CHECK(!app.source.Newest());
    bool black = false;
    for (int i = 0; i < 30 && !black; ++i) black = reader.Next()->Black();
    CHECK(black);
    for (int i = 0; i < 15; ++i) CHECK(reader.Next()->Black());
    Wait(300ms);
    CHECK_EQ(app.said, std::string(kGone)); // Once.
}

TEST(cancel_and_the_source_of_before_goes_on)
{
    TestWindow window({ 640, 360 });
    App app;
    Reader reader;
    const QStringList cancel{ QStringLiteral("cancel") };
    CHECK_EQ(app.Choose(cancel), std::string("cancelled;"));
    CHECK(reader.Next()->Black());
    CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
    CHECK_EQ(app.Choose(cancel), std::string("cancelled;"));
    window.Tell(QStringLiteral("colour #00ff00"));
    Expect(app, { 640, 360 }, kGreen, __LINE__);
    ExpectCamera(reader, { 0, 0, 1280, 720 }, kGreenYuv, __LINE__);
}

TEST(a_still_window_is_there_each_time_it_is_picked)
{
    TestWindow window({ 640, 360 });
    App app;
    for (int i = 0; i < 6; ++i) {
        CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
        Expect(app, { 640, 360 }, kBlue, __LINE__);
    }
    CHECK_EQ(app.said, std::string());
}

TEST(a_monitor_then_a_window_then_the_monitor)
{
    TestWindow window({ 640, 360 });
    App app;
    const QStringList monitor{ QStringLiteral("monitor") };
    CHECK_EQ(app.Choose(monitor), std::string("shown;"));
    CHECK(app.Now() == (Size{ 1920, 1080 }));
    CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
    Expect(app, { 640, 360 }, kBlue, __LINE__);
    CHECK_EQ(app.Choose(monitor), std::string("shown;"));
    CHECK(app.Now() == (Size{ 1920, 1080 }));
    CHECK_EQ(app.said, std::string());
}

TEST(while_nobody_needs_it_it_rests_and_then_goes_on)
{
    TestWindow window({ 640, 360 });
    App app;
    CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
    Expect(app, { 640, 360 }, kBlue, __LINE__);
    app.source.SetNeeded(false);
    Wait(300ms);
    window.Tell(QStringLiteral("colour #00ff00"));
    Wait(700ms);
    Expect(app, { 640, 360 }, kBlue, __LINE__); // It did not look.
    app.source.SetNeeded(true); // The window is still again, and its new picture comes all the same.
    Expect(app, { 640, 360 }, kGreen, __LINE__);
    CHECK_EQ(app.said, std::string());
}

TEST(a_covered_window_stays_whole)
{
    TestWindow window({ 640, 360 });
    App app;
    CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
    TestWindow other({ 1500, 900 }, QStringLiteral("DeskCam cover"));
    window.Tell(QStringLiteral("colour #ffffff"));
    Expect(app, { 640, 360 }, kWhite, __LINE__);
}

TEST(a_minimised_window_keeps_its_last_picture)
{
    TestWindow window({ 640, 360 });
    App app;
    CHECK_EQ(app.ChooseWindow(), std::string("shown;"));
    Expect(app, { 640, 360 }, kBlue, __LINE__);
    window.Tell(QStringLiteral("minimise"));
    Wait(1500ms);
    Expect(app, { 640, 360 }, kBlue, __LINE__);
    CHECK_EQ(app.said, std::string());
}

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    if (argc < 2) return 2;
    folder = QString::fromLocal8Bit(argv[1]);
    return check::RunAll(argc > 2 ? argv[2] : "");
}
