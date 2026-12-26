// The installed package on a real Xfce desktop with its panel, tray and notifications: started from the list of apps and
// used with the mouse and keyboard of the X server, as a person does. Runs in the container of `bun run linux:desktop`,
// inside of xfce/session.sh. A container has no camera devices, so the picture is read off the preview on the screen.
//   xfce_tests <folder of tray.js and window.js> [part of a name]
#include "../../tests/check.h"
#include "desktop.h"
#include "instance.h"
#include "x11_window.h"

#include <QDir>
#include <QFile>
#include <QSettings>
#include <array>
#include <cmath>

using namespace deskcam;
using namespace std::chrono_literals;

namespace {
const QString kApp = QStringLiteral("DeskCam"), kPicker = QStringLiteral("Choose window or monitor..."),
              kUse = QStringLiteral("Use this source"), kHide = QStringLiteral("Hide title bar"), kQuit = QStringLiteral("Quit"),
              kResolution = QStringLiteral("Resolution"), kReceive = QStringLiteral("Receive from my machines");
const std::string kNoSource = "No source. Choose a window or monitor.";
constexpr uint32_t kWhite = 0xffffff, kBlack = 0;

std::string Mouse(const QStringList& words) { return User(QStringLiteral("../xfce/mouse.js"), words); }
void Tray(const QString& item, const QString& below = {})
{
    Mouse(below.isEmpty() ? QStringList{ QStringLiteral("tray"), item } : QStringList{ QStringLiteral("tray"), item, below });
}
void Click(const QString& role, const QString& name) { Mouse({ QStringLiteral("click"), kApp, role, name }); }
void Shows(const QString& program, const QString& text) { Mouse({ QStringLiteral("shown"), program, text }); }
std::string Items() { return User(QStringLiteral("tray.js"), { QStringLiteral("items") }); }
// The first grey line: what is shown.
std::string Line()
{
    const std::string all = Items();
    return all.substr(1, all.find(")\n") - 1);
}
void ExpectLine(const std::string& want, int line)
{
    std::string got;
    if (!Within(kBusy, [&] { return (got = Line()) == want; })) check::Fail(__FILE__, line, "it says " + got);
}

int Running()
{
    int count = 0;
    for (const QString& id : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs)) {
        QFile name(QStringLiteral("/proc/%1/comm").arg(id));
        count += name.open(QIODevice::ReadOnly) && name.readAll().trimmed() == "deskcam";
    }
    return count;
}

QSettings Settings() { return QSettings(QStringLiteral("DeskCam"), QLatin1String(kNormalInstance.settings)); }

// Started by its entry in the list of apps, and ended by its menu.
struct DeskCam {
    explicit DeskCam(bool keepSettings = false)
    {
        CHECK_EQ(Running(), 0);
        if (!keepSettings) QFile::remove(Settings().fileName());
        Launch();
        Shows(kApp, QStringLiteral("No source."));
    }
    ~DeskCam() { QProcess::execute(QStringLiteral("pkill"), { QStringLiteral("-x"), QStringLiteral("deskcam") }); Within(kBusy, [] { return !Running(); }); }
    static void Launch()
    {
        QProcess::execute(QStringLiteral("gio"), { QStringLiteral("launch"), QStringLiteral("/usr/share/applications/%1.desktop").arg(QLatin1String(kAppId)) });
    }
    void Quits() const
    {
        Tray(kQuit);
        CHECK(Within(kBusy, [] { return !Running(); }));
    }
};

// What is on the screen now.
class Shot {
public:
    Shot(const XClient& x, std::array<int, 4> place) : width_(place[2])
    {
        const auto reply = Own(xcb_get_image_reply(x.c, xcb_get_image(x.c, XCB_IMAGE_FORMAT_Z_PIXMAP, x.root, int16_t(place[0]), int16_t(place[1]),
                                                                    uint16_t(place[2]), uint16_t(place[3]), ~0u), nullptr));
        CHECK(reply);
        const auto* const pixels = reinterpret_cast<const uint32_t*>(xcb_get_image_data(reply.get()));
        pixels_.assign(pixels, pixels + size_t(place[2]) * place[3]);
    }
    // In thousandths of its width and height.
    uint32_t At(int x, int y) const
    {
        const size_t height = pixels_.size() / width_;
        return pixels_[(height - 1) * y / 1000 * width_ + (width_ - 1) * x / 1000] & 0xffffff;
    }

private:
    size_t width_;
    std::vector<uint32_t> pixels_;
};

bool Near(uint32_t a, uint32_t b)
{
    for (int shift = 0; shift < 24; shift += 8)
        if (std::abs(int(a >> shift & 255) - int(b >> shift & 255)) > 13) return false; // Pure blue loses 12 on its way.
    return true;
}

// The preview, without what its frame adds when it is not as wide as a picture: DeskCam's window opens with 640x360 for it.
class Preview {
public:
    Preview()
    {
        std::istringstream words(Mouse({ QStringLiteral("box"), kApp, QStringLiteral("filler"), QStringLiteral("Preview") }));
        std::array<int, 4> box{};
        for (int& n : box) words >> n;
        const int width = std::min(box[2], box[3] * 16 / 9), height = width * 9 / 16;
        place_ = { box[0] + (box[2] - width) / 2, box[1] + (box[3] - height) / 2, width, height };
    }
    void Expect(int x, int y, uint32_t want, int line) const
    {
        uint32_t got = 0;
        if (Within(kBusy, [&] { return Near(got = Shot(x_, place_).At(x, y), want); })) return;
        char text[80];
        std::snprintf(text, sizeof text, "the preview has %06x at %d %d, not %06x", got, x, y, want);
        check::Fail(__FILE__, line, text);
    }
    void Middle(uint32_t want, int line) const { Expect(500, 500, want, line); }

private:
    XClient x_;
    std::array<int, 4> place_;
};

void Pick(const QString& title)
{
    Click(QStringLiteral("button"), kPicker);
    Click(QStringLiteral("list item"), title);
    Click(QStringLiteral("button"), kUse);
}

XWindow::Look Plain(uint32_t colour)
{
    return { .x = 60, .y = 160, .size = { 640, 360 }, .title = kTitle.toStdString(), .plain = colour };
}
}

TEST(from_the_list_of_apps_with_icon_menu_and_notification)
{
    const DeskCam deskcam;
    // There is no camera device in a container, and DeskCam says what to do about it.
    Shows(QStringLiteral("xfce4-notifyd"), QStringLiteral("No DeskCam camera"));
    CHECK_EQ(Items(), "(" + kNoSource + ")\n(The DeskCam camera is not installed.)\n"
        "(Run sudo apt install linux-main-modules-v4l2loopback-$(uname -r), then restart.)\n"
        "Choose window or monitor...\nChoose camera\nShow preview\nStart camera\nResolution\nHide title bar*\nSend to\n"
        "Receive from my machines\nAbout DeskCam\nQuit");
    Tray(QStringLiteral("About DeskCam"));
    Shows(kApp, QStringLiteral("Version "));
    deskcam.Quits();
}

TEST(a_picked_window_is_shown_without_and_with_its_bar)
{
    constexpr uint32_t green = 0x20a040; // Not white: Xfce's bar nearly is, on a window that is not the active one.
    XWindow window(Plain(green));
    const DeskCam deskcam;
    Pick(kTitle);
    ExpectLine("Showing a window", __LINE__);
    const Preview preview;
    preview.Middle(green, __LINE__);
    preview.Expect(500, 4, green, __LINE__); // No bar.
    Tray(kHide);
    CHECK(Within(kBusy, [&] { return Items().find("\nHide title bar\n") != std::string::npos; }));
    preview.Expect(500, 30, 0xf6f5f4, __LINE__);
    preview.Middle(green, __LINE__);
    Tray(kHide);
    preview.Expect(500, 4, green, __LINE__);
}

TEST(a_window_is_shown_while_it_is_covered_moved_resized_and_minimised)
{
    XWindow window(Plain(0x20a040));
    const DeskCam deskcam;
    Pick(kTitle);
    const Preview preview;
    preview.Middle(0x20a040, __LINE__);
    {
        XWindow cover({ .x = 0, .y = 30, .size = { 900, 1200 }, .title = "On top", .above = true, .plain = 0xff0000 });
        Wait(500ms);
        preview.Middle(0x20a040, __LINE__);
    }
    window.Move(200, 700, { 640, 360 });
    Wait(500ms);
    preview.Middle(0x20a040, __LINE__);
    preview.Expect(2, 500, 0x20a040, __LINE__);
    window.Move(200, 700, { 360, 360 }); // Now with black beside it.
    preview.Expect(2, 500, kBlack, __LINE__);
    preview.Middle(0x20a040, __LINE__);
    window.Minimise();
    CHECK(Within(kBusy, [&] { return !window.Mapped(); }));
    Wait(500ms);
    preview.Middle(0x20a040, __LINE__);
    window.Restore();
    window.Move(200, 700, { 640, 360 });
    preview.Expect(2, 500, 0x20a040, __LINE__);
}

TEST(a_closed_source_is_black_with_a_notification)
{
    XWindow window(Plain(kWhite));
    const DeskCam deskcam;
    Pick(kTitle);
    const Preview preview;
    preview.Middle(kWhite, __LINE__);
    window.Close();
    preview.Middle(kBlack, __LINE__);
    ExpectLine("The window was closed. Choose another source.", __LINE__);
    Shows(QStringLiteral("xfce4-notifyd"), QStringLiteral("The source is gone"));
}

TEST(the_monitor_is_shown_with_what_is_on_it)
{
    XWindow window({ .x = 0, .y = 700, .size = { 900, 700 }, .title = kTitle.toStdString(), .plain = 0x20a040 });
    const DeskCam deskcam;
    Click(QStringLiteral("button"), kPicker);
    Click(QStringLiteral("list item"), QStringLiteral("Monitor VNC-0  (2560 x 1440)"));
    Click(QStringLiteral("button"), kUse);
    ExpectLine("Showing a monitor", __LINE__);
    Preview().Expect(150, 750, 0x20a040, __LINE__);
}

// A real program that draws its own bar, here in red, and its own shadow.
TEST(a_bar_that_the_app_draws_stays_without_the_shadow)
{
    TestWindow window({ 640, 360 });
    const DeskCam deskcam;
    Pick(kTitle);
    const Preview preview;
    preview.Middle(0x0000ff, __LINE__);
    preview.Expect(500, 10, 0xff0000, __LINE__);
    preview.Expect(500, 990, 0x0000ff, __LINE__);
}

TEST(closed_into_the_tray_and_opened_by_its_icon_and_by_a_second_start)
{
    const DeskCam deskcam;
    const auto open = [] {
        XClient x;
        for (const uint32_t id : x.Property(x.root, "_NET_CLIENT_LIST")) {
            const auto name = Own(xcb_get_property_reply(x.c, xcb_get_property(x.c, 0, id, x.Atom("_NET_WM_NAME"), XCB_ATOM_ANY, 0, 100), nullptr));
            if (name && std::string(static_cast<const char*>(xcb_get_property_value(name.get())), size_t(xcb_get_property_value_length(name.get()))) == "DeskCam")
                return true;
        }
        return false;
    };
    CHECK(open());
    const auto close = [&] {
        Click(QStringLiteral("filler"), QStringLiteral("Preview")); // Or the desktop could be the active one, and asks to log out.
        QProcess::execute(QStringLiteral("xdotool"), { QStringLiteral("key"), QStringLiteral("alt+F4") });
        CHECK(Within(kBusy, [&] { return !open(); }));
        CHECK_EQ(Running(), 1);
    };
    close();
    Mouse({ QStringLiteral("icon") });
    CHECK(Within(kBusy, open));
    close();
    Tray(QStringLiteral("Show preview"));
    CHECK(Within(kBusy, open));
    close();
    DeskCam::Launch();
    CHECK(Within(kBusy, open));
    CHECK(Within(kBusy, [] { return Running() == 1; }));
}

TEST(after_a_restart_the_resolution_is_kept_and_the_source_and_receive_are_not)
{
    XWindow window(Plain(kWhite));
    {
        const DeskCam deskcam;
        Pick(kTitle);
        Tray(kResolution, QStringLiteral("1920 x 1080"));
        CHECK(Within(kBusy, [] { return Settings().value(QStringLiteral("Height")).toInt() == 1080; }));
        Tray(kReceive);
        CHECK(Within(kBusy, [] { return Items().find("Receive from my machines*") != std::string::npos; }));
        deskcam.Quits();
    }
    const DeskCam deskcam(true);
    CHECK_EQ(User(QStringLiteral("tray.js"), { QStringLiteral("items"), kResolution }), std::string("1280 x 720\n1920 x 1080*"));
    CHECK(Items().find("Receive from my machines*") == std::string::npos);
    ExpectLine(kNoSource, __LINE__);
    Preview().Middle(kBlack, __LINE__);
}

// 125 %, as the desktop's settings call it: fonts at 120 dots to an inch.
TEST(on_a_display_with_a_scale_of_125_percent)
{
    const auto dots = [](const QString& n) {
        CHECK_EQ(QProcess::execute(QStringLiteral("xfconf-query"), { QStringLiteral("-c"), QStringLiteral("xsettings"), QStringLiteral("-p"), QStringLiteral("/Xft/DPI"),
                                                                    QStringLiteral("-n"), QStringLiteral("-t"), QStringLiteral("int"), QStringLiteral("-s"), n }), 0);
        Wait(500ms);
    };
    dots(QStringLiteral("120"));
    qputenv("DESKCAM_SCALE", "1.25");
    try {
        XWindow window(Plain(kWhite));
        const DeskCam deskcam;
        Pick(kTitle);
        const Preview preview;
        preview.Middle(kWhite, __LINE__);
        preview.Expect(500, 4, kWhite, __LINE__);
        preview.Expect(2, 500, kWhite, __LINE__);
        preview.Expect(998, 996, kWhite, __LINE__);
    } catch (...) {
        dots(QStringLiteral("96"));
        qunsetenv("DESKCAM_SCALE");
        throw;
    }
    qunsetenv("DESKCAM_SCALE");
    dots(QStringLiteral("96"));
}

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    if (argc < 2) return 2;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    folder = QString::fromLocal8Bit(argv[1]);
    return check::RunAll(argc > 2 ? argv[2] : "");
}
