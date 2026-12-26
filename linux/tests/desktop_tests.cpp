// DeskCam itself on a real GNOME: the program is started, used as a person uses it, and its camera is read as a call app
// reads it. Runs in the virtual machine of `bun run linux:e2e`, inside of gnome/session.sh.
//   desktop_tests <folder of app.js and the others> <deskcam> <way>
// The way is what the user has: `tray` (the icon and its menu), `alone` (a desktop without a tray, so only the window),
// `webcam` (as `tray`, with an installed camera), `copies` (two cameras, for DeskCam and its test copy), `receive` (the
// same with the tray, and with a system that only pretends to sleep), `send` (the two test copies, with the tray),
// `missing` (no camera module), `installed` (the package, with the tray) or `calls` (the same, seen by browsers and a call
// app). Two are other desktops: `x11`, inside of x11.sh with our own list, and `plasma`, inside of plasma/session.sh.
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
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <cmath>
#include <set>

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
    if (!Within(kBusy, [&] { return (got = Lines()) == want; })) check::Fail(__FILE__, line, "it says " + got);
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
    if (!Within(kBusy, [&] { return dump.state() == QProcess::NotRunning; })) return "pw-dump hangs";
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
        process.start(program, &instance == &kNormalInstance ? QStringList()
            : &instance == &kTestInstance ? QStringList{ QLatin1String(kTestCopyOption) }
                                          : QStringList{ QLatin1String(kTestCopyOption), QLatin1String(kSecondOption) });
        CHECK(process.waitForStarted());
    }
    ~DeskCam()
    {
        process.kill();
        process.waitForFinished();
    }
    bool Runs() const { return process.state() == QProcess::Running; }
    bool Ends(std::chrono::milliseconds time = kBusy)
    {
        return Within(time, [&] { return !Runs(); }) && process.exitStatus() == QProcess::NormalExit && !process.exitCode();
    }

    QProcess process;
};

// Started, and ready to be used.
struct Ready : DeskCam {
    explicit Ready(bool keepSettings = false) : DeskCam(keepSettings)
    {
        CHECK(Within(kBusy, [] { return Listed(); }));
        ExpectLines(kNoSource, __LINE__);
    }
};

void Answer(const QStringList& answer)
{
    const std::string question = User(Dialog(), answer);
    CHECK_EQ(question.substr(0, question.find_first_of(".:")),
             std::string(OnPlasma() ? "Choose what to share with DeskCam" : "DeskCam wants to share your screen"));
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
        CHECK(check::OneOfThree([&] {
            const auto start = Clock::now();
            int pictures = 0;
            while (Clock::now() - start < 3s) pictures += app.Next().has_value();
            std::printf("      %d pictures in 3 s\n", pictures);
            return pictures >= 88 && pictures <= 92;
        }));
        window.Tell(QStringLiteral("colour #00ff00"));
        ExpectMiddle(app, kGreenYuv, __LINE__);
    }

    Click(kStop);
    CHECK(Within(kBusy, [] { return !Listed(); }));
    ExpectLines(kShown + "\nThe camera is stopped.", __LINE__);
    Click(kStart);
    CHECK(Within(kBusy, [] { return Listed(); }));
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
    CHECK(Within(kBusy, [] { return Stream().empty(); })); // And the desktop shares nothing.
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
    // On the screen. First, because the desktop takes it away after some seconds, and the rest stays.
    User(QStringLiteral("app.js"), { QStringLiteral("notification"), QStringLiteral("The source is gone") });
    ExpectMiddle(app, kBlackYuv, __LINE__);
    ExpectLines("The window was closed or is no longer shared. Choose another source.", __LINE__);
}

TEST(both_a_second_start_opens_the_window_of_the_first)
{
    Ready deskcam;
    CHECK(WindowIsOpen());
    if (tray) {
        User(QStringLiteral("app.js"), { QStringLiteral("close") });
        CHECK(Within(kBusy, [] { return !WindowIsOpen(); }));
    }
    DeskCam second(true);
    CHECK(second.Ends());
    CHECK(deskcam.Runs());
    CHECK(Within(kBusy, [] { return WindowIsOpen(); }));
    CHECK(Listed());
}

TEST(both_a_minimised_window_needs_no_picture)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    PickWindow();
    CHECK(Within(kBusy, [] { return Stream() == "running"; })); // The preview is open.
    User(QStringLiteral("app.js"), { QStringLiteral("minimise") });
    CHECK(Within(kBusy, [] { return Stream() != "running"; }));
    ExpectCamera(720, kBlueYuv, __LINE__); // An app has it all the same.
}

TEST(tray_has_the_whole_menu)
{
    Ready deskcam;
    CHECK_EQ(User(QStringLiteral("tray.js"), { QStringLiteral("items") }),
             "(" + kNoSource + ")\nChoose window or monitor...\nChoose camera\nShow preview\nStop camera\nResolution\n"
             "(Hide title bar (not possible on Wayland))\nSend to\nReceive from my machines\nAbout DeskCam\nQuit");
}

TEST(tray_stays_when_the_window_is_closed)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    PickWindow();
    CHECK(Within(kBusy, [] { return Stream() == "running"; }));
    User(QStringLiteral("app.js"), { QStringLiteral("close") });
    CHECK(Within(kBusy, [] { return !WindowIsOpen(); }));
    CHECK(Within(kBusy, [] { return Stream() != "running"; })); // Nobody looks, so the desktop makes no picture.
    CHECK(deskcam.Runs());
    ExpectCamera(720, kBlueYuv, __LINE__);
    Click(QStringLiteral("Show preview"));
    CHECK(Within(kBusy, [] { return WindowIsOpen(); }));
    CHECK(Within(kBusy, [] { return Stream() == "running"; }));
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
    CHECK(Within(kBusy, [&] { return webcam.On(); })); // The window shows it.
    ExpectCamera(720, kRedYuv, __LINE__);
    User(QStringLiteral("app.js"), { QStringLiteral("close") });
    CHECK(Within(kBusy, [&] { return !webcam.On(); }));
    auto last = Clock::now();
    {
        Reader app;
        ExpectMiddle(app, kRedYuv, __LINE__);
        CHECK(webcam.On());
        CHECK(check::OneOfThree([&] {
            const auto start = Clock::now();
            int pictures = 0;
            while (Clock::now() - start < 3s) pictures += app.Next().has_value();
            std::printf("      %d pictures in 3 s\n", pictures);
            return pictures >= 88 && pictures <= 92;
        }));
        last = Clock::now();
    }
    CHECK(Within(kBusy, [&] { return !webcam.On(); }));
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
    CHECK(Within(kBusy, [&] { return !webcam.On(); }));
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
        Within(kBusy, [&] { return dump.state() == QProcess::NotRunning; });
        return dump.readAllStandardOutput();
    };
    CHECK(Within(kBusy, [&] { return nodes().contains("\"DeskCam (V4L2)\"") && nodes().contains("\"vivid (V4L2)\""); }));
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
    CHECK(Within(kBusy, [&] { return Listed() && Listed(name); }));
    CHECK(Camera() != Camera(name));
    CHECK(normal.Runs() && copy.Runs());
    normal.process.kill();
    CHECK(Within(kBusy, [] { return !Listed(); }));
    CHECK(Listed(name));
    CHECK(copy.Runs());
    Click(kResolution, kLarge);
    CHECK(Within(kBusy, [] { return QFile::exists(SettingsFile(kTestInstance)); }));
    CHECK(!QFile::exists(SettingsFile(kNormalInstance)));
}

// Receiving, with the test copy: it listens on 127.0.0.1, and the test sender is the other machine.

namespace {
const QString kReceive = QStringLiteral("Receive from my machines");
const std::string kCopy = kTestInstance.camera, kReceiving = "Receiving from test-sender (direct)",
                  kWaiting = "Waiting for one of your machines";

// The other machine, as a program of its own.
struct Sender {
    explicit Sender(const QStringList& arguments = {})
    {
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(QFileInfo(program).path() + QStringLiteral("/deskcam_test_sender"), arguments);
        CHECK(process.waitForStarted());
    }
    ~Sender()
    {
        process.kill();
        process.waitForFinished();
    }
    bool Says(const std::string& words, std::chrono::milliseconds time = kBusy)
    {
        return Within(time, [&] { return (said += process.readAll().toStdString()).find(words) != std::string::npos; });
    }
    QProcess process;
    std::string said;
};

void Allow() { User(QStringLiteral("app.js"), { QStringLiteral("button"), QStringLiteral("Allow") }); }

// The test copy with Receive on, and the machine allowed if it was asked about.
struct Receives : DeskCam {
    explicit Receives(bool keepSettings = false) : DeskCam(keepSettings, kTestInstance)
    {
        CHECK(Within(kBusy, [] { return Listed(kCopy); }));
        ExpectLines(kNoSource, __LINE__);
        CHECK(!Switched());
        CHECK(Sender().Says("refused: nobody listens"));
        Click(kReceive);
        ExpectLines(kWaiting, __LINE__);
        CHECK(Switched());
    }
    static bool Switched()
    {
        const std::string items = User(QStringLiteral("tray.js"), { QStringLiteral("items") }) + "\n";
        CHECK(items.find("Receive from my machines") != std::string::npos);
        return items.find("Receive from my machines*\n") != std::string::npos;
    }
};

// Where the black bar of the drawing is, in pixels from the left, or -1: then it is no picture of the sender.
int Bar(const std::vector<uint8_t>& picture, size_t width, size_t height)
{
    const uint8_t* const row = picture.data() + height / 4 * width; // Red and green.
    size_t bar = 0;
    while (bar < width && row[bar] > 45) ++bar;
    if (bar + 64 > width) return -1;
    const auto colour = [&](size_t x, int want) { return (x + 8 >= bar && x < bar + 72) || std::abs(row[x] - want) < 6; };
    return colour(width / 4, 78) && colour(width * 3 / 4, 146) ? int(bar) : -1;
}

void UntilReceived(Reader& reader)
{
    std::vector<uint8_t> picture;
    for (int i = 0; i < 150; ++i)
        if (reader.Next(&picture) && Bar(picture, reader.Format().width, reader.Format().height) >= 0) return;
    throw std::runtime_error("the sender's picture is not in the camera");
}

void ExpectBlack(Reader& reader)
{
    for (const auto end = Clock::now() + 1s; Clock::now() < end;)
        if (const auto seen = reader.Next(); seen && seen->Black()) return;
    throw std::runtime_error("the camera does not turn black");
}

// Reads for 3 seconds, and counts the pictures that an app gets and how many of them are others than before.
bool Gets30(Reader& reader)
{
    std::vector<uint8_t> picture;
    int all = 0, others = 0, before = -1;
    double worst = 0;
    auto last = Clock::now();
    for (const auto start = Clock::now(); Clock::now() - start < 3s;) {
        CHECK(reader.Next(&picture));
        const int bar = Bar(picture, reader.Format().width, reader.Format().height);
        CHECK(bar >= 0); // Never black or broken in between.
        ++all, others += std::exchange(before, bar) != bar;
        const auto now = Clock::now();
        worst = std::max(worst, std::chrono::duration<double, std::milli>(now - std::exchange(last, now)).count());
    }
    std::printf("      %u: %d pictures in 3 s, %d of them new, at most %.0f ms apart\n", reader.Format().height, all, others, worst);
    return others >= 88 && others <= 92 && all <= others + 6;
}
}

// Try it, step 1 of L7.
TEST(receive_the_picture_of_the_other_machine_is_in_the_camera_at_30_a_second)
{
    Receives deskcam;
    Reader app(kCopy);
    Sender sender;
    CHECK(sender.Says("the owner is asked"));
    ExpectLines("test-sender asks to send its picture", __LINE__);
    User(QStringLiteral("app.js"), { QStringLiteral("notification"), QStringLiteral("A machine asks to send its picture") });
    CHECK(app.Next()->Black()); // Nothing before the answer.
    Allow();
    CHECK(sender.Says("let in"));
    CHECK(sender.Says("camera in use, 1280x720"));
    UntilReceived(app);
    ExpectLines(kReceiving, __LINE__);
    CHECK(check::OneOfThree([&] { return Gets30(app); }));

    sender.process.terminate(); // Without CLOSE, like a machine that dies.
    ExpectBlack(app);
    ExpectLines(kWaiting + "\nBlack: The connection to test-sender was lost.", __LINE__);
    User(QStringLiteral("app.js"), { QStringLiteral("notification"), QStringLiteral("The picture ended") });
}

TEST(receive_in_1080_and_only_while_somebody_looks)
{
    Receives deskcam;
    Click(kResolution, kLarge);
    Sender sender({ QStringLiteral("--seconds"), QStringLiteral("60") });
    Allow();
    CHECK(sender.Says("camera in use, 1920x1080")); // The window is open.
    ExpectLines(kReceiving, __LINE__);
    User(QStringLiteral("app.js"), { QStringLiteral("close") });
    CHECK(sender.Says("camera not in use, 1920x1080"));
    ExpectLines("Connected to test-sender (direct)\nNo app uses the camera, and the window is not shown", __LINE__);
    sender.said.clear();
    {
        Reader app(kCopy);
        CHECK(sender.Says("camera in use, 1920x1080"));
        UntilReceived(app);
        CHECK(check::OneOfThree([&] { return Gets30(app); }));
        Click(kReceive); // Off, while an app reads.
        CHECK(sender.Says("closed by the receiver, reason 1"));
        ExpectBlack(app);
    }
    ExpectLines(kNoSource, __LINE__);
    CHECK(Sender().Says("refused: nobody listens"));
}

// Step 2.
TEST(receive_every_bad_sample_closes_the_connection_and_deskcam_goes_on)
{
    Receives deskcam;
    Reader app(kCopy);
    {
        Sender sender;
        Allow();
        UntilReceived(app);
    }
    int count = 0;
    const QDir samples(QStringLiteral(DESKCAM_SAMPLES "/to-receiver/bad"));
    for (const QString& name : samples.entryList({ QStringLiteral("*.bin") })) {
        QFile text(samples.filePath(QString(name).replace(QStringLiteral(".bin"), QStringLiteral(".txt"))));
        CHECK(text.open(QIODevice::ReadOnly));
        const auto lines = text.readAll().trimmed().split('\n');
        const QByteArray error = lines.last().mid(6);
        const std::string want = error == "version" ? "closed by the receiver, reason 2"
            : error != "cut-short" && lines.first().startsWith("hello") ? "closed by the receiver, reason 6" : "closed without a word";
        Sender sender({ QStringLiteral("--file"), samples.filePath(name) });
        if (!sender.Says(want)) check::Fail(__FILE__, __LINE__, name.toStdString() + " (" + error.toStdString() + "): " + sender.said);
        CHECK(deskcam.Runs());
        ++count;
    }
    std::printf("      %d samples\n", count);
    CHECK(count > 20);
    CHECK_EQ(Lines().substr(0, kWaiting.size()), kWaiting);
    Sender sender;
    UntilReceived(app);
    ExpectLines(kReceiving, __LINE__);
}

// Step 3.
TEST(receive_is_off_after_a_restart_and_the_machine_is_remembered)
{
    {
        Receives deskcam;
        Sender sender;
        Allow();
        CHECK(sender.Says("let in"));
        Click(kQuit);
        CHECK(deskcam.Ends());
        CHECK(sender.Says("closed by the receiver, reason 1"));
    }
    {
        Receives deskcam(true); // Which first checks that it is off and that nobody listens.
        Sender sender;
        CHECK(sender.Says("let in")); // Without a question.
    } // Killed with Receive on, as in a crash.
    Receives deskcam(true);
    Click(QStringLiteral("Allowed machines"), QStringLiteral("Remove test-sender"));
    Sender sender;
    CHECK(sender.Says("the owner is asked"));
    User(QStringLiteral("app.js"), { QStringLiteral("button"), QStringLiteral("Refuse") });
    CHECK(sender.Says("closed by the receiver, reason 3"));
    ExpectLines(kWaiting + "\nBlack: You refused test-sender.", __LINE__);
}

TEST(receive_tells_the_other_machine_before_the_computer_sleeps)
{
    Receives deskcam;
    {
        Sender sender;
        Allow();
        CHECK(sender.Says("let in"));
        const auto start = Clock::now();
        QProcess::startDetached(QStringLiteral("sudo"), { QStringLiteral("systemctl"), QStringLiteral("suspend") });
        CHECK(sender.Says("closed by the receiver, reason 9"));
        std::printf("      told after %lld ms\n", static_cast<long long>((Clock::now() - start) / 1ms));
    }
    ExpectLines(kWaiting + "\nBlack: This computer went to sleep.", __LINE__);
    Wait(4s); // It wakes after 3 seconds.
    Sender sender;
    CHECK(sender.Says("let in"));
    ExpectLines(kReceiving, __LINE__);
}

// Sending, between the two test copies: each is another machine for the other. Both are used by their tray icon.

namespace {
const std::string kOtherCopy = kSecondTestInstance.camera, kSending = "Sending to test-receiver (direct)";

// Whose tray icon the user is at.
void At(const DeskCam& deskcam) { qputenv("DESKCAM_TEST_PROCESS", QByteArray::number(deskcam.process.processId())); }

// The second copy, with Receive on and the first allowed.
struct Other : DeskCam {
    Other() : DeskCam(false, kSecondTestInstance)
    {
        At(*this);
        CHECK(Within(kBusy, [] { return Listed(kOtherCopy); }));
        ExpectLines(kNoSource, __LINE__);
        QSettings settings(SettingsFile(kSecondTestInstance), QSettings::IniFormat);
        settings.beginWriteArray(QStringLiteral("AllowedMachines"), 1);
        settings.setArrayIndex(0);
        settings.setValue(QStringLiteral("StableID"), QStringLiteral("nTESTSENDER"));
        settings.setValue(QStringLiteral("UserID"), QStringLiteral("1"));
        settings.setValue(QStringLiteral("Name"), QStringLiteral("test-sender"));
        settings.endArray();
        settings.sync();
        Click(kReceive);
        ExpectLines(kWaiting, __LINE__);
    }
};

bool Offers(const std::string& item)
{
    return ("\n" + User(QStringLiteral("tray.js"), { QStringLiteral("items") }) + "\n").find("\n" + item + "\n") != std::string::npos;
}
// The first look asks Tailscale, and the answer is there a moment later.
void Send(const std::string& first, const std::string& after = {})
{
    Offers("Send to");
    Wait(1s);
    Click(QStringLiteral("Send to"), QStringLiteral("test-receiver"));
    ExpectLines(first + "\n" + kSending + after, __LINE__);
}
}

// L8, steps 1, 2 and 4.
TEST(send_a_window_to_the_other_copy_and_another_one_over_the_same_connection)
{
    TestWindow window({ 640, 360 });
    Other other;
    User(QStringLiteral("app.js"), { QStringLiteral("close") });
    {
        DeskCam deskcam(false, kTestInstance);
        At(deskcam);
        CHECK(Within(kBusy, [] { return Listed(kCopy); }));
        ExpectLines(kNoSource, __LINE__);
        CHECK(Offers("Send to") && !Offers("Stop sending"));
        PickWindow();
        User(QStringLiteral("app.js"), { QStringLiteral("close") });
        CHECK(Within(kBusy, [] { return Stream() != "running"; })); // Nobody looks.
        Reader app(kOtherCopy);
        Send(kShown);
        ExpectMiddle(app, kBlueYuv, __LINE__); // GNOME gives a still window again to whoever begins to look.
        CHECK(Offers("Stop sending") && !Offers("Send to"));
        window.Tell(QStringLiteral("colour #00ff00"));
        ExpectMiddle(app, kGreenYuv, __LINE__);

        window.Close();
        ExpectMiddle(app, kBlackYuv, __LINE__);
        ExpectLines("The window was closed or is no longer shared. Choose another source.\n" + kSending, __LINE__);
        TestWindow second({ 640, 360 });
        Click(kChoose);
        Answer({ QStringLiteral("window"), kTitle });
        ExpectLines(kShown + "\n" + kSending, __LINE__);
        ExpectMiddle(app, kBlueYuv, __LINE__);
        At(other);
        ExpectLines(kReceiving, __LINE__); // It says it here if the connection ended in between.
        At(deskcam);

        Click(QStringLiteral("Stop sending"));
        ExpectBlack(app);
        ExpectLines(kShown, __LINE__);
        Send(kShown);
        ExpectMiddle(app, kBlueYuv, __LINE__);
    } // Killed while it sends, as in a crash.
    At(other);
    ExpectLines(kWaiting + "\nBlack: The connection to test-sender was lost.", __LINE__);
    DeskCam deskcam(true, kTestInstance);
    At(deskcam);
    ExpectLines(kNoSource, __LINE__);
    CHECK(Offers("Send to") && !Offers("Stop sending"));
    At(other);
    Wait(2s);
    ExpectLines(kWaiting + "\nBlack: The connection to test-sender was lost.", __LINE__); // Nobody came.
}

// Step 3.
TEST(send_never_sends_on_what_is_received)
{
    Other other;
    DeskCam deskcam(false, kTestInstance);
    At(deskcam);
    CHECK(Within(kBusy, [] { return Listed(kCopy); }));
    ExpectLines(kNoSource, __LINE__);
    Click(kReceive);
    Reader app(kCopy), there(kOtherCopy);
    Sender sender;
    Allow();
    UntilReceived(app);
    Send(kReceiving, "\nIt gets: black, no source");
    int pictures = 0;
    for (const auto end = Clock::now() + 3s; Clock::now() < end; ++pictures) CHECK(there.Next()->Black());
    std::printf("      %d pictures there, all black\n", pictures);
    CHECK(pictures > 60);
    UntilReceived(app);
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
    CHECK(Within(kBusy, [] { return Stream() == "running"; }));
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

// The package, started as a person starts it: by its entry in the list of apps.
TEST(installed_starts_from_the_list_of_apps_and_shows_a_window)
{
    TestWindow window({ 640, 360 });
    QProcess::execute(QStringLiteral("gio"), { QStringLiteral("launch"), QStringLiteral("/usr/share/applications/%1.desktop").arg(QLatin1String(kAppId)) });
    CHECK(Within(kBusy, [] { return Listed(); }));
    ExpectLines(kNoSource, __LINE__);
    CHECK_EQ(Running(), 1);
    PickWindow(); // The dialog says that DeskCam asks, which it has from the same entry.
    Reader app;
    ExpectMiddle(app, kBlueYuv, __LINE__);
    Click(kQuit);
    ExpectMiddle(app, kBlackYuv, __LINE__);
    CHECK(Within(kBusy, [] { return Running() == 0; }));
}

// Does something with the test window as Plasma's window manager does it for its user.
void OnWindow(const QString& what)
{
    CHECK_EQ(QProcess::execute(QStringLiteral("sh"), { folder + QStringLiteral("/../plasma/window.sh"), kTitle, what }), 0);
}

// Waits until the camera shows the whole test window of 16:9 and nothing else: red above and `below` underneath, up to
// all four edges but for the corners, which are round.
void ExpectWhole(Reader& reader, Yuv below, int line)
{
    std::vector<uint8_t> picture;
    std::string wrong;
    const uint32_t width = reader.Format().width, height = reader.Format().height;
    const auto check = [&](uint32_t x, uint32_t y, Yuv want) {
        if (wrong.empty() && std::abs(picture[size_t(y) * width + x] - want.y) > 3)
            wrong = std::to_string(x) + "," + std::to_string(y) + " is " + std::to_string(picture[size_t(y) * width + x]);
    };
    for (int i = 0; i < 150; ++i) {
        CHECK(reader.Next(&picture));
        wrong.clear();
        for (uint32_t x = height / 8; x < width - height / 8; ++x) check(x, 0, kRedYuv), check(x, height - 1, below);
        for (uint32_t y = height / 3; y < height - height / 8; ++y) check(0, y, below), check(width - 1, y, below);
        if (wrong.empty()) return;
    }
    check::Fail(__FILE__, line, "the camera is wrong at " + wrong);
}

// Also run with a scale of 125 %.
TEST(plasma_a_window_is_whole_while_it_is_moved_resized_covered_and_minimised)
{
    TestWindow window({ 640, 360 });
    Ready deskcam;
    PickWindow();
    Reader app;
    ExpectWhole(app, kBlueYuv, __LINE__);
    OnWindow(QStringLiteral("w.frameGeometry = {x: 700, y: 400, width: 640, height: 360}"));
    ExpectWhole(app, kBlueYuv, __LINE__);
    OnWindow(QStringLiteral("w.frameGeometry = {x: 1300, y: 700, width: 640, height: 360}")); // Partly off the monitor.
    window.Tell(QStringLiteral("colour #00ff00"));
    ExpectWhole(app, kGreenYuv, __LINE__);
    OnWindow(QStringLiteral("w.frameGeometry = {x: 100, y: 100, width: 960, height: 540}"));
    ExpectWhole(app, kGreenYuv, __LINE__);
    {
        TestWindow cover({ 1500, 800 }, QStringLiteral("DeskCam cover"));
        window.Tell(QStringLiteral("colour #0000ff"));
        ExpectWhole(app, kBlueYuv, __LINE__);
    }
    OnWindow(QStringLiteral("w.minimized = true"));
    Wait(1s);
    ExpectWhole(app, kBlueYuv, __LINE__);
    ExpectLines(kShown, __LINE__);
    OnWindow(QStringLiteral("w.minimized = false"));
    window.Tell(QStringLiteral("colour #00ff00"));
    ExpectWhole(app, kGreenYuv, __LINE__);
}

// A window that was picked, seen at the other end of a call: by the two browsers, as Ubuntu installs them, and by a call
// app that opens the camera itself.
void Call(const QStringList& command, const QString& colour = QStringLiteral("32,160,64"))
{
    TestWindow window({ 640, 360 });
    window.Tell(QStringLiteral("colour #20a040"));
    Ready deskcam;
    PickWindow();
    QProcess call;
    call.setProcessChannelMode(QProcess::ForwardedChannels);
    call.start(folder + QStringLiteral("/../call/") + command[0], command.mid(1) + QStringList{ colour });
    CHECK(Within(120s, [&] { return call.state() == QProcess::NotRunning; }));
    CHECK_EQ(call.exitCode(), 0);
    CHECK(deskcam.Runs());
}
TEST(calls_in_one_browser) { Call({ QStringLiteral("call.py"), QStringLiteral("firefox") }); }
TEST(calls_in_the_other_browser) { Call({ QStringLiteral("call.py"), QStringLiteral("chromium") }); }
TEST(calls_in_a_call_app) { Call({ QStringLiteral("sip.py") }); }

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
    tray = way == "tray" || way == "webcam" || way == "receive" || way == "send" || way == "installed" || way == "calls" || way == "plasma";
    // A fourth word is a part of a name, to run some of them.
    if (argc > 4) return check::RunAll(argv[4]);
    const int both = way == "tray" || way == "alone" || way == "plasma" ? check::RunAll("both_") : 0;
    const int byTray = way == "plasma" ? check::RunAll("tray_") : 0;
    return check::RunAll(way + "_") | both | byTray;
}
