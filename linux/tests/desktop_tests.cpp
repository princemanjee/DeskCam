// DeskCam itself on a real GNOME: the program is started, used as a person uses it, and its camera is read as a call app
// reads it. Runs in the virtual machine of `bun run linux:e2e`, inside of gnome/session.sh.
//   desktop_tests <folder of app.js and the others> <deskcam> <way>
// The way is what the user has: `tray` (the icon and its menu), `alone` (a desktop without a tray, so only the window),
// `webcam` (as `tray`, with an installed camera), `copies` (two cameras, for DeskCam and its test copy) or `missing` (no camera module). `x11` is another desktop: inside
// of x11.sh, with our own list.
#include "../../tests/check.h"
#include "call_app.h"
#include "desktop.h"
#include "instance.h"
#include "webcam.h"
#include "x11_window.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>

using namespace deskcam;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
QString program;
bool tray = false;
const QString kChoose = QStringLiteral("Choose window or monitor..."), kStop = QStringLiteral("Stop camera"),
              kStart = QStringLiteral("Start camera"), kResolution = QStringLiteral("Resolution"),
              kLarge = QStringLiteral("1920 x 1080"), kSmall = QStringLiteral("1280 x 720"), kQuit = QStringLiteral("Quit"),
              kCamera = QStringLiteral("Choose camera");
const std::string kNoSource = "No source. Choose a window or monitor.", kShown = "Showing a window",
                  kWebcamShown = std::string("Showing ") + Webcam::kName;

// By the menu of the tray, or by the one in the window.
QString Way() { return tray ? QStringLiteral("tray.js") : QStringLiteral("app.js"); }
void Click(const QString& item, const QString& size = {})
{
    User(Way(), QStringList{ QStringLiteral("menu"), item } + (size.isEmpty() ? QStringList() : QStringList{ size }));
}
std::string Lines() { return User(Way(), { QStringLiteral("lines") }); }
void ExpectLines(const std::string& want, int line)
{
    std::string got;
    if (!Within(5s, [&] { return (got = Lines()) == want; })) check::Fail(__FILE__, line, "it says " + got);
}
bool WindowIsOpen() { return User(QStringLiteral("app.js"), { QStringLiteral("shown") }) == "yes"; }

// What a call app looks for in its list of cameras.
bool Listed(const std::string& name = "DeskCam")
{
    const int fd = open(Camera(name).c_str(), O_RDWR | O_CLOEXEC);
    v4l2_capability can{};
    const int failed = ioctl(fd, VIDIOC_QUERYCAP, &can);
    close(fd);
    CHECK_EQ(failed, 0);
    return can.device_caps & V4L2_CAP_VIDEO_CAPTURE;
}

// How many programs of this name run, by what the kernel says.
int Running()
{
    int count = 0;
    for (const QString& id : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs)) {
        QFile name(QStringLiteral("/proc/%1/comm").arg(id));
        count += name.open(QIODevice::ReadOnly) && name.readAll().trimmed() == "deskcam";
    }
    return count;
}

// What PipeWire says about the stream of the window: "running" while the desktop makes pictures. Empty without one.
std::string Stream()
{
    QProcess dump;
    dump.start(QStringLiteral("pw-dump"), QStringList());
    if (!Within(5s, [&] { return dump.state() == QProcess::NotRunning; })) return "pw-dump hangs";
    for (const auto& thing : QJsonDocument::fromJson(dump.readAllStandardOutput()).array()) {
        const auto info = thing.toObject().value(QStringLiteral("info")).toObject();
        const auto about = info.value(QStringLiteral("props")).toObject();
        if (about.value(QStringLiteral("media.name")).toString() == QStringLiteral("DeskCam")
            && about.value(QStringLiteral("media.class")).toString().startsWith(QStringLiteral("Stream/")))
            return info.value(QStringLiteral("state")).toString().toStdString();
    }
    return {};
}

QString SettingsFile(const Instance& instance)
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/DeskCam/%1.conf").arg(QLatin1String(instance.settings));
}

struct DeskCam {
    explicit DeskCam(bool keepSettings = false, const Instance& instance = kNormalInstance)
    {
        if (!keepSettings) QFile::remove(SettingsFile(instance));
        process.setProcessChannelMode(QProcess::ForwardedChannels);
        process.start(program, &instance == &kTestInstance ? QStringList{ QLatin1String(kTestCopyOption) } : QStringList());
        CHECK(process.waitForStarted());
    }
    ~DeskCam()
    {
        process.kill();
        process.waitForFinished();
    }
    bool Runs() const { return process.state() == QProcess::Running; }
    bool Ends(std::chrono::milliseconds time = 3s)
    {
        return Within(time, [&] { return !Runs(); }) && process.exitStatus() == QProcess::NormalExit && !process.exitCode();
    }

    QProcess process;
};

// Started, and ready to be used.
struct Ready : DeskCam {
    explicit Ready(bool keepSettings = false) : DeskCam(keepSettings)
    {
        CHECK(Within(5s, [] { return Listed(); }));
        ExpectLines(kNoSource, __LINE__);
    }
};

void Answer(const QStringList& answer)
{
    const std::string question = User(QStringLiteral("dialog.js"), answer);
    CHECK_EQ(question.substr(0, question.find('.')), std::string("DeskCam wants to share your screen"));
}
void PickWindow()
{
    Click(kChoose);
    Answer({ QStringLiteral("window"), kTitle });
    ExpectLines(kShown, __LINE__);
}

struct Yuv {
    int y, u, v;
};
constexpr Yuv kBlueYuv{ 32, 240, 118 }, kGreenYuv{ 173, 42, 26 }, kRedYuv{ 63, 102, 240 }, kBlackYuv{ 16, 128, 128 };

// Reads the camera until its middle has this colour, for at most 3 seconds.
void ExpectMiddle(Reader& reader, Yuv want, int line)
{
    std::vector<uint8_t> picture;
    const size_t width = reader.Format().width, height = reader.Format().height;
    const size_t luma = width * height, small = height / 4 * (width / 2) + width / 4;
    Yuv got{};
    for (int i = 0; i < 90; ++i) {
        CHECK(reader.Next(&picture));
        got = { picture[height / 2 * width + width / 2], picture[luma + small], picture[luma * 5 / 4 + small] };
        if (std::abs(got.y - want.y) <= 2 && std::abs(got.u - want.u) <= 2 && std::abs(got.v - want.v) <= 2) return;
    }
    check::Fail(__FILE__, line, "the middle is " + std::to_string(got.y) + " " + std::to_string(got.u) + " " + std::to_string(got.v));
}
void ExpectCamera(uint32_t height, Yuv want, int line)
{
    Reader reader;
    if (reader.Format().height != height) check::Fail(__FILE__, line, "the height is " + std::to_string(reader.Format().height));
    ExpectMiddle(reader, want, line);
}
}

// Try it, step 1.
TEST(both_pick_stop_start_change_the_resolution_quit)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    ExpectCamera(720, kBlackYuv, __LINE__);
    PickWindow();
    {
        Reader app;
        ExpectMiddle(app, kBlueYuv, __LINE__);
        const auto start = Clock::now();
        int pictures = 0;
        while (Clock::now() - start < 3s) pictures += app.Next().has_value();
        std::printf("      %d pictures in 3 s\n", pictures);
        CHECK(pictures >= 88 && pictures <= 92);
        window.Tell(QStringLiteral("colour #00ff00"));
        ExpectMiddle(app, kGreenYuv, __LINE__);
    }

    Click(kStop);
    CHECK(Within(3s, [] { return !Listed(); }));
    ExpectLines(kShown + "\nThe camera is stopped.", __LINE__);
    Click(kStart);
    CHECK(Within(3s, [] { return Listed(); }));
    ExpectLines(kShown, __LINE__);
    ExpectCamera(720, kGreenYuv, __LINE__); // Without another dialog, which nobody would answer.

    Click(kResolution, kLarge);
    Wait(500ms);
    ExpectCamera(1080, kGreenYuv, __LINE__);
    {
        Reader app;
        ExpectMiddle(app, kGreenYuv, __LINE__);
        Click(kResolution, kSmall);
        ExpectLines(kShown + "\nThe camera changes to 1280 x 720 when the app stops using it.", __LINE__);
        ExpectMiddle(app, kGreenYuv, __LINE__); // It goes on in its size.
    }
    ExpectLines(kShown, __LINE__);
    ExpectCamera(720, kGreenYuv, __LINE__);

    // Step 4: nothing is left.
    CHECK(!Stream().empty());
    Click(kQuit);
    CHECK(deskcam.Ends());
    CHECK_EQ(Running(), 0);
    CHECK(!Listed());
    CHECK(!QDBusConnection::sessionBus().interface()->isServiceRegistered(QLatin1String(kNormalInstance.service)));
    CHECK(Within(3s, [] { return Stream().empty(); })); // And the desktop shares nothing.
}

// Step 2.
TEST(both_after_a_restart_the_resolution_is_kept_and_the_source_is_not)
{
    TestWindow window({ 640, 360 });
    {
        Ready deskcam;
        PickWindow();
        Click(kResolution, kLarge);
        Wait(500ms);
        ExpectCamera(1080, kBlueYuv, __LINE__);
        Click(kQuit);
        CHECK(deskcam.Ends());
    }
    {
        Ready deskcam(true); // Which has no source.
        ExpectCamera(1080, kBlackYuv, __LINE__);
        CHECK(Stream().empty());
    } // Killed, as in a crash.
    Ready deskcam(true);
    ExpectCamera(1080, kBlackYuv, __LINE__);
}

TEST(both_an_app_that_reads_while_deskcam_quits_gets_black)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    PickWindow();
    Reader app;
    ExpectMiddle(app, kBlueYuv, __LINE__);
    Click(kQuit);
    CHECK(deskcam.Ends());
    ExpectMiddle(app, kBlackYuv, __LINE__);
}

TEST(both_a_closed_source_is_black_with_a_message_and_a_notification)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    PickWindow();
    Reader app;
    ExpectMiddle(app, kBlueYuv, __LINE__);
    window.Close();
    ExpectMiddle(app, kBlackYuv, __LINE__);
    ExpectLines("The window was closed or is no longer shared. Choose another source.", __LINE__);
    User(QStringLiteral("app.js"), { QStringLiteral("notification"), QStringLiteral("The source is gone") }); // On the screen.
}

TEST(both_a_second_start_opens_the_window_of_the_first)
{
    Ready deskcam;
    CHECK(WindowIsOpen());
    if (tray) {
        User(QStringLiteral("app.js"), { QStringLiteral("close") });
        CHECK(Within(3s, [] { return !WindowIsOpen(); }));
    }
    DeskCam second(true);
    CHECK(second.Ends());
    CHECK(deskcam.Runs());
    CHECK(Within(3s, [] { return WindowIsOpen(); }));
    CHECK(Listed());
}

TEST(both_a_minimised_window_needs_no_picture)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    PickWindow();
    CHECK(Within(5s, [] { return Stream() == "running"; })); // The preview is open.
    User(QStringLiteral("app.js"), { QStringLiteral("minimise") });
    CHECK(Within(8s, [] { return Stream() != "running"; }));
    ExpectCamera(720, kBlueYuv, __LINE__); // An app has it all the same.
}

TEST(tray_has_the_whole_menu)
{
    Ready deskcam;
    CHECK_EQ(User(QStringLiteral("tray.js"), { QStringLiteral("items") }),
             "(" + kNoSource + ")\nChoose window or monitor...\nChoose camera\nShow preview\nStop camera\nResolution\n"
             "(Hide title bar (not possible on Wayland))\nAbout DeskCam\nQuit");
}

TEST(tray_stays_when_the_window_is_closed)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    PickWindow();
    CHECK(Within(5s, [] { return Stream() == "running"; }));
    User(QStringLiteral("app.js"), { QStringLiteral("close") });
    CHECK(Within(3s, [] { return !WindowIsOpen(); }));
    CHECK(Within(3s, [] { return Stream() != "running"; })); // Nobody looks, so the desktop makes no picture.
    CHECK(deskcam.Runs());
    ExpectCamera(720, kBlueYuv, __LINE__);
    Click(QStringLiteral("Show preview"));
    CHECK(Within(3s, [] { return WindowIsOpen(); }));
    CHECK(Within(3s, [] { return Stream() == "running"; }));
}

// Step 3, with all of the above.
TEST(alone_closing_the_window_quits)
{
    Ready deskcam;
    User(QStringLiteral("app.js"), { QStringLiteral("close") });
    CHECK(deskcam.Ends());
    CHECK_EQ(Running(), 0);
    CHECK(!Listed());
}

TEST(alone_the_button_opens_the_dialog)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    User(QStringLiteral("app.js"), { QStringLiteral("button"), kChoose });
    Answer({ QStringLiteral("window"), kTitle });
    ExpectCamera(720, kBlueYuv, __LINE__);
    User(QStringLiteral("app.js"), { QStringLiteral("button"), kChoose });
    Answer({ QStringLiteral("cancel") });
    ExpectLines(kShown, __LINE__);
    ExpectCamera(720, kBlueYuv, __LINE__);
}

// L6, step 1.
TEST(webcam_is_shown_and_off_3_seconds_after_the_last_reader)
{
    Webcam webcam;
    webcam.Show("100% Red");
    Ready deskcam;
    CHECK(!webcam.On());
    Click(kCamera, QString::fromLatin1(Webcam::kName));
    ExpectLines(kWebcamShown, __LINE__);
    CHECK(Within(5s, [&] { return webcam.On(); })); // The window shows it.
    ExpectCamera(720, kRedYuv, __LINE__);
    User(QStringLiteral("app.js"), { QStringLiteral("close") });
    CHECK(Within(5s, [&] { return !webcam.On(); }));
    auto last = Clock::now();
    {
        Reader app;
        ExpectMiddle(app, kRedYuv, __LINE__);
        CHECK(webcam.On());
        const auto start = Clock::now();
        int pictures = 0;
        while (Clock::now() - start < 3s) pictures += app.Next().has_value();
        std::printf("      %d pictures in 3 s\n", pictures);
        CHECK(pictures >= 88 && pictures <= 92);
        last = Clock::now();
    }
    CHECK(Within(10s, [&] { return !webcam.On(); }));
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - last);
    std::printf("      off %lld ms after the last reader\n", static_cast<long long>(took.count()));
    CHECK(took > 1s && took < 3s);
    CHECK(Listed()); // DeskCam's own camera stays.
}

TEST(webcam_that_is_unplugged_is_black_with_a_message_and_a_notification)
{
    Webcam webcam;
    webcam.Show("100% Red");
    Ready deskcam;
    Click(kCamera, QString::fromLatin1(Webcam::kName));
    Reader app;
    ExpectMiddle(app, kRedYuv, __LINE__);
    webcam.Unplug();
    ExpectMiddle(app, kBlackYuv, __LINE__);
    ExpectLines("The camera was unplugged. Choose another source.", __LINE__);
    User(QStringLiteral("app.js"), { QStringLiteral("notification"), QStringLiteral("The source is gone") });
    CHECK(deskcam.Runs());
}

TEST(webcam_and_a_window_take_the_place_of_each_other)
{
    Webcam webcam;
    webcam.Show("100% Red");
    TestWindow window({ 640, 360 });
    Ready deskcam;
    PickWindow();
    Reader app;
    ExpectMiddle(app, kBlueYuv, __LINE__);
    Click(kCamera, QString::fromLatin1(Webcam::kName));
    ExpectMiddle(app, kRedYuv, __LINE__);
    PickWindow();
    ExpectMiddle(app, kBlueYuv, __LINE__);
    CHECK(Within(3s, [&] { return !webcam.On(); }));
}

// PipeWire lists DeskCam's camera when it was there before PipeWire.
TEST(webcam_list_leaves_out_deskcam)
{
    Webcam webcam;
    Ready deskcam;
    QProcess::execute(QStringLiteral("systemctl"), { QStringLiteral("--user"), QStringLiteral("restart"), QStringLiteral("wireplumber") });
    const auto nodes = [] {
        QProcess dump;
        dump.start(QStringLiteral("pw-dump"), QStringList());
        Within(5s, [&] { return dump.state() == QProcess::NotRunning; });
        return dump.readAllStandardOutput();
    };
    CHECK(Within(10s, [&] { return nodes().contains("\"DeskCam (V4L2)\"") && nodes().contains("\"vivid (V4L2)\""); }));
    Wait(1s);
    Click(kCamera, QString::fromLatin1(Webcam::kName)); // It is there again, although it is another node now.
    ExpectLines(kWebcamShown, __LINE__);
    bool clicked = true;
    try {
        Click(kCamera, QStringLiteral("DeskCam (V4L2)"));
    } catch (const std::exception&) {
        clicked = false;
    }
    CHECK(!clicked);
}

TEST(copies_have_their_own_camera_and_settings)
{
    DeskCam normal(false, kNormalInstance);
    DeskCam copy(false, kTestInstance);
    const std::string name = kTestInstance.camera;
    CHECK(Within(5s, [&] { return Listed() && Listed(name); }));
    CHECK(Camera() != Camera(name));
    CHECK(normal.Runs() && copy.Runs());
    normal.process.kill();
    CHECK(Within(3s, [] { return !Listed(); }));
    CHECK(Listed(name));
    CHECK(copy.Runs());
    Click(kResolution, kLarge);
    CHECK(Within(3s, [] { return QFile::exists(SettingsFile(kTestInstance)); }));
    CHECK(!QFile::exists(SettingsFile(kNormalInstance)));
}

TEST(missing_camera_says_what_to_run_and_the_window_goes_on)
{
    TestWindow window({ 640, 360 });
    DeskCam deskcam;
    const std::string missing = "\nThe DeskCam camera is not installed.\n"
                                "Run sudo apt install linux-main-modules-v4l2loopback-$(uname -r), then restart.";
    ExpectLines(kNoSource + missing, __LINE__);
    Click(kChoose);
    Answer({ QStringLiteral("window"), kTitle });
    ExpectLines(kShown + missing, __LINE__);
    CHECK(Within(5s, [] { return Stream() == "running"; }));
    Click(kQuit);
    CHECK(deskcam.Ends());
}

// The brightness of the camera's picture in the middle of a row: so many percent down from the top.
int Row(Reader& reader, uint32_t percent)
{
    std::vector<uint8_t> picture;
    CHECK(reader.Next(&picture));
    const size_t width = reader.Format().width;
    return picture[reader.Format().height * percent / 100 * width + width / 2];
}

TEST(x11_a_window_picked_in_our_list_is_in_the_camera_with_and_without_its_bar)
{
    WaitForManager();
    XWindow window({ .size = { 640, 360 }, .title = kTitle.toStdString(), .plain = 0xffffff });
    constexpr Yuv white{ 235, 128, 128 };
    {
        Ready deskcam;
        User(QStringLiteral("list.js"), { kTitle });
        ExpectLines(kShown, __LINE__);
        XWindow cover({ .x = 0, .y = 0, .size = { 1600, 1000 }, .above = true, .plain = 0xff0000 });
        Reader app;
        ExpectMiddle(app, white, __LINE__);
        CHECK_EQ(Row(app, 0), 235);
        window.Close();
        ExpectMiddle(app, kBlackYuv, __LINE__);
        ExpectLines("The window was closed. Choose another source.", __LINE__);
    }
    XWindow again({ .size = { 640, 360 }, .title = kTitle.toStdString(), .plain = 0xffffff });
    QSettings(QStringLiteral("DeskCam"), QLatin1String(kNormalInstance.settings)).setValue(QStringLiteral("HideTitleBar"), false);
    Ready deskcam(true);
    User(QStringLiteral("list.js"), { kTitle });
    Reader app;
    ExpectMiddle(app, white, __LINE__);
    CHECK(Row(app, 2) != 235);
}

// A real program that draws its own bar, which is red, and its own shadow.
TEST(x11_a_bar_that_the_app_draws_stays_without_the_shadow)
{
    WaitForManager();
    TestWindow window({ 640, 360 });
    Ready deskcam;
    User(QStringLiteral("list.js"), { kTitle });
    ExpectLines(kShown, __LINE__);
    Reader app;
    ExpectMiddle(app, kBlueYuv, __LINE__);
    CHECK_EQ(Row(app, 1), 63); // Red.
    CHECK_EQ(Row(app, 99), kBlueYuv.y);
}

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    if (argc < 4) return 2;
    folder = QString::fromLocal8Bit(argv[1]);
    program = QString::fromLocal8Bit(argv[2]);
    const std::string way = argv[3];
    tray = way == "tray" || way == "webcam";
    // A fourth word is a part of a name, to run some of them.
    if (argc > 4) return check::RunAll(argv[4]);
    const int both = way == "tray" || way == "alone" ? check::RunAll("both_") : 0;
    return check::RunAll(way + "_") | both;
}
