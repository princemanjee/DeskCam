// The whole app without a desktop: its real menu and window, which nobody sees, with a made-up portal, made-up screens
// and a made-up camera. There is no tray here; that and the real camera are in desktop_tests.cpp. Needs a message bus
// and a running PipeWire (linux/tests/session.sh).
#include "../../tests/check.h"
#include "made_up_camera.h"
#include "made_up_login.h"
#include "made_up_portal.h"
#include "made_up_screen.h"
#include "made_up_webcam.h"
#include "menu.h"
#include "sender.h"

#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDialog>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <chrono>
#include <cstring>
#include <thread>

using namespace deskcam;
using namespace std::chrono_literals;
using namespace deskcam::testing;

namespace {
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };
const QString kChoose = QStringLiteral("Choose window or monitor...");
const QString kNoSource = QStringLiteral("No source. Choose a window or monitor.");
const QString kWindowGone = QStringLiteral("The window was closed or is no longer shared. Choose another source.");

template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    for (const auto end = std::chrono::steady_clock::now() + time; !done();) {
        if (std::chrono::steady_clock::now() > end) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // As the app's own loop does.
    }
    return true;
}

// The desktop's notifications, as "title: text".
class MadeUpNotifications : public QDBusVirtualObject {
public:
    MadeUpNotifications() : bus_(QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("notifications")))
    {
        CHECK(bus_.registerVirtualObject(QStringLiteral("/org/freedesktop/Notifications"), this));
        CHECK(bus_.registerService(QStringLiteral("org.freedesktop.Notifications")));
    }
    ~MadeUpNotifications() override
    {
        bus_.unregisterService(QStringLiteral("org.freedesktop.Notifications"));
        QDBusConnection::disconnectFromBus(QStringLiteral("notifications"));
    }
    bool handleMessage(const QDBusMessage& call, const QDBusConnection&) override
    {
        if (call.member() != QStringLiteral("Notify")) return false;
        const auto a = call.arguments();
        shown << a.value(3).toString() + QStringLiteral(": ") + a.value(4).toString();
        return bus_.send(call.createReply(1u));
    }
    QString introspect(const QString&) const override { return {}; }

    QStringList shown;

private:
    QDBusConnection bus_;
};

struct Test {
    explicit Test(bool keepSettings = false, bool installed = true)
    {
        if (!keepSettings) {
            QSettings(QStringLiteral("DeskCam"), QLatin1String(kTestInstance.settings)).clear();
            QFile::remove(QString::fromStdString(NoTailscaleFile()));
        }
        camera.SetInstalled(installed);
        app = std::make_unique<App>(kTestInstance, camera.Opener());
        QObject::connect(app.get(), &App::quit, [this] { quit = true; });
        if (installed) CHECK(Within(3s, [&] { return camera.Open(); }));
    }

    // The items that are there, a grey one in brackets, a chosen one with a star.
    QStringList Items(const QMenu* menu = nullptr)
    {
        QStringList items;
        for (const QAction* a : (menu ? menu : &app->Menu())->actions())
            if (!a->isSeparator() && a->isVisible())
                items << (a->isEnabled() ? a->text() : QStringLiteral("(%1)").arg(a->text())) + (a->isChecked() ? QStringLiteral("*") : QString());
        return items;
    }
    QAction* Item(const QString& text, const QMenu* menu = nullptr)
    {
        for (QAction* a : (menu ? menu : &app->Menu())->actions())
            if (a->text() == text && a->isVisible()) return a;
        check::Fail(__FILE__, __LINE__, "the menu has no " + text.toStdString() + ", but " + Items(menu).join(QStringLiteral("; ")).toStdString());
    }
    void Click(const QString& text)
    {
        CHECK(Item(text)->isEnabled());
        Item(text)->trigger();
    }
    QMenu* Cameras() { return Item(QStringLiteral("Choose camera"))->menu(); }
    bool Lists(const QString& cameras)
    {
        return Within(3s, [&] { return Items(Cameras()).join(QStringLiteral("; ")) == cameras; });
    }
    void ClickCamera(const QString& name)
    {
        CHECK(Lists(name));
        Item(name, Cameras())->trigger();
    }
    void ClickSize(const QString& text) { Item(text, Item(QStringLiteral("Resolution"))->menu())->trigger(); }
    QString Line() { return app->ItsWindow().findChild<QLabel*>()->text(); }
    bool Says(const QString& line)
    {
        return Within(3s, [&] { return Line() == line; });
    }
    QPushButton* Button(const QString& text)
    {
        for (auto* const b : app->ItsWindow().findChildren<QPushButton*>())
            if (b->text() == text) return b;
        return nullptr;
    }
    // The colour in the middle of the window's picture.
    QColor Middle()
    {
        const QImage all = app->ItsWindow().grab().toImage();
        return all.pixelColor(all.width() / 2, all.height() / 2);
    }

    // Opens the dialog by the menu, picks the window in it and gives its first picture.
    void Pick(uint8_t grey, uint kind = 2)
    {
        portal.node = window->Node(), portal.kind = kind;
        Click(kChoose);
        Paint(grey);
        CHECK(Says(kind == 2 ? QStringLiteral("Showing a window") : QStringLiteral("Showing a monitor")));
    }
    void Paint(uint8_t grey)
    {
        CHECK(Within(3s, [&] { return window->Watched(); }));
        CHECK(window->Show([&](uint8_t* bgra, uint32_t stride) { std::memset(bgra, grey, size_t(stride) * 36); }));
    }

    // Before the portal: PipeWire's library asks that for the rights of its threads, and waits for them when it ends.
    std::unique_ptr<MadeUpScreen> window = std::make_unique<MadeUpScreen>(Size{ 64, 36 }, false);
    MadeUpPortal portal;
    MadeUpNotifications notifications;
    MadeUpCamera camera;
    bool quit = false;
    std::unique_ptr<App> app;
};
}

TEST(it_starts_with_the_window_the_camera_and_no_source)
{
    Test t;
    CHECK(t.app->ItsWindow().isVisible());
    CHECK(t.camera.Now() == k720);
    CHECK(t.Says(kNoSource));
    CHECK_EQ(t.Items().join(QStringLiteral("; ")).toStdString(),
             std::string("(No source. Choose a window or monitor.); Choose window or monitor...; Choose camera; Show preview; Stop camera; "
                         "Resolution; Receive from my machines; About DeskCam; Quit"));
    CHECK_EQ(t.Items(t.Item(QStringLiteral("Resolution"))->menu()).join(QStringLiteral("; ")).toStdString(),
             std::string("1280 x 720*; 1920 x 1080"));
}

TEST(everything_in_the_tray_is_in_the_window_too)
{
    Test t;
    CHECK(t.Button(kChoose));
    auto* const button = t.Button(QStringLiteral("Menu"));
    CHECK(button && button->menu());
    CHECK_EQ(t.Items(button->menu()).join(QLatin1Char(';')).toStdString(), t.Items().join(QLatin1Char(';')).toStdString());
    CHECK_EQ(t.Items(t.Item(QStringLiteral("Resolution"), button->menu())->menu()).size(), 2);
}

TEST(what_is_picked_is_in_the_camera_and_in_the_window)
{
    Test t;
    t.camera.SetRead(true);
    t.Pick(255);
    CHECK(Within(3s, [&] { return t.camera.Middle() == 235; }));
    CHECK(Within(3s, [&] { return t.Middle() == QColor(255, 255, 255); }));
    t.Paint(0);
    CHECK(Within(3s, [&] { return t.camera.Middle() == 16 && t.Middle() == QColor(0, 0, 0); }));
    CHECK(t.notifications.shown.isEmpty());
}

TEST(a_monitor_is_said_to_be_one)
{
    Test t;
    t.Pick(255, 1);
    CHECK_EQ(t.Items().first().toStdString(), std::string("(Showing a monitor)"));
}

TEST(the_menus_list_the_cameras)
{
    Test t;
    CHECK(t.Lists(QStringLiteral("(No camera found)")));
    auto camera = std::make_unique<MadeUpWebcam>(MadeUpWebcam::About{ "Black & white" });
    CHECK(t.Lists(QStringLiteral("Black && white")));
    QMenu* const other = t.Item(QStringLiteral("Choose camera"), t.Button(QStringLiteral("Menu"))->menu())->menu();
    CHECK_EQ(t.Items(other).join(QLatin1Char(';')).toStdString(), std::string("Black && white"));
    t.ClickCamera(QStringLiteral("Black && white"));
    CHECK(t.Says(QStringLiteral("Showing Black & white")));
    CHECK(t.Lists(QStringLiteral("Black && white*")));
    CHECK_EQ(t.Items(other).join(QLatin1Char(';')).toStdString(), std::string("Black && white*"));
    camera.reset();
    CHECK(t.Lists(QStringLiteral("(No camera found)")));
}

// Try it, step 1.
TEST(a_camera_is_shown_and_unplugged_with_a_message)
{
    Test t;
    t.camera.SetRead(true);
    auto camera = std::make_unique<MadeUpWebcam>();
    t.ClickCamera(QStringLiteral("Made-up camera"));
    CHECK(t.Says(QStringLiteral("Showing Made-up camera")));
    CHECK(Within(4s, [&] { return t.camera.Middle() == 235 && t.Middle() == QColor(255, 255, 255); }));
    CHECK(t.notifications.shown.isEmpty());
    camera.reset();
    const QString gone = QStringLiteral("The camera was unplugged. Choose another source.");
    CHECK(t.Says(gone));
    CHECK(Within(3s, [&] { return t.camera.Middle() == 16 && t.Middle() == QColor(0, 0, 0); }));
    CHECK(Within(3s, [&] { return !t.notifications.shown.isEmpty(); }));
    CHECK_EQ(t.notifications.shown.join(QLatin1Char(';')).toStdString(), "The source is gone: " + gone.toStdString());
    CHECK(t.camera.Open()); // The call goes on.
}

TEST(a_camera_is_off_3_seconds_after_the_last_who_looks)
{
    Test t;
    t.camera.SetRead(true);
    MadeUpWebcam camera;
    t.ClickCamera(QStringLiteral("Made-up camera"));
    CHECK(Within(4s, [&] { return t.camera.Middle() == 235; }));
    t.camera.SetRead(false);
    Within(3s, [] { return false; });
    CHECK(camera.On()); // The window shows it.
    t.camera.SetRead(true);
    t.app->ItsWindow().showMinimized();
    Within(3s, [] { return false; });
    CHECK(camera.On()); // The app reads it.
    t.camera.SetRead(false);
    CHECK(Within(3s, [&] { return !camera.On(); }));
    CHECK(t.Says(QStringLiteral("Showing Made-up camera")));
    t.camera.SetRead(true);
    CHECK(Within(4s, [&] { return camera.On() && t.camera.Middle() == 235; }));
}

TEST(choosing_a_camera_opens_the_window_and_starts_a_stopped_camera)
{
    Test t;
    MadeUpWebcam camera;
    CHECK(t.Lists(QStringLiteral("Made-up camera")));
    t.Click(QStringLiteral("Stop camera"));
    t.app->ItsWindow().showMinimized();
    CHECK(Within(3s, [&] { return !t.camera.Open(); }));
    t.ClickCamera(QStringLiteral("Made-up camera"));
    CHECK(!t.app->ItsWindow().isMinimized());
    CHECK(Within(4s, [&] { return t.camera.Open() && t.Middle() == QColor(255, 255, 255); }));
    t.Click(QStringLiteral("Stop camera"));
    CHECK(t.Says(QStringLiteral("Showing Made-up camera\nThe camera is stopped.")));
    CHECK(Within(3s, [&] { return t.Middle() == QColor(255, 255, 255); })); // The window goes on.
}

TEST(a_camera_and_a_window_take_the_place_of_each_other)
{
    Test t;
    t.camera.SetRead(true);
    MadeUpWebcam camera;
    camera.SetGrey(125);
    t.Pick(255);
    CHECK(Within(3s, [&] { return t.camera.Middle() == 235; }));
    camera.SetSilent(true);
    t.ClickCamera(QStringLiteral("Made-up camera"));
    CHECK(Within(3s, [&] { return !t.window->Watched(); })); // Nothing is shared any more,
    CHECK(Within(3s, [&] { return t.portal.Count(QStringLiteral("Close session")) == 1; }));
    CHECK(Within(3s, [&] { return camera.On(); }));
    CHECK_EQ(t.camera.Middle(), 235); // and its last picture stays until the camera has one.
    camera.SetSilent(false);
    CHECK(Within(3s, [&] { return std::abs(t.camera.Middle() - 125) <= 2; }));

    t.portal.user = MadeUpPortal::User::Cancels;
    t.Click(kChoose);
    CHECK(Within(3s, [&] { return t.portal.Count(QStringLiteral("Close session")) == 2; }));
    CHECK(camera.On());
    CHECK(t.Says(QStringLiteral("Showing Made-up camera")));

    t.portal.user = MadeUpPortal::User::Shares;
    t.Pick(255);
    CHECK(Within(3s, [&] { return t.camera.Middle() == 235 && !camera.On(); }));
    CHECK(t.Lists(QStringLiteral("Made-up camera")));
    CHECK(t.notifications.shown.isEmpty());
}

TEST(a_camera_without_a_picture_is_said_and_start_tries_it_again)
{
    Test t;
    MadeUpWebcam camera;
    camera.SetSilent(true);
    t.ClickCamera(QStringLiteral("Made-up camera"));
    const QString why = QStringLiteral("The camera gives no picture. Choose another source.");
    CHECK(Within(8s, [&] { return t.Line() == why; }));
    CHECK(Within(3s, [&] { return t.notifications.shown == QStringList{ QStringLiteral("No picture from the camera: ") + why }; }));
    CHECK(Within(3s, [&] { return !camera.On(); }));
    camera.SetSilent(false);
    t.Click(QStringLiteral("Stop camera"));
    CHECK(t.Says(why + QStringLiteral("\nThe camera is stopped.")));
    t.Click(QStringLiteral("Start camera"));
    CHECK(t.Says(QStringLiteral("Showing Made-up camera")));
    CHECK(Within(3s, [&] { return t.Middle() == QColor(255, 255, 255); }));
}

TEST(after_quit_the_camera_is_off)
{
    Test t;
    MadeUpWebcam camera;
    t.ClickCamera(QStringLiteral("Made-up camera"));
    CHECK(Within(4s, [&] { return camera.On(); }));
    t.Click(QStringLiteral("Quit"));
    CHECK(t.quit);
    CHECK(Within(1s, [&] { return !camera.On(); }));
}

TEST(stop_and_start_keep_the_source)
{
    Test t;
    t.camera.SetRead(true);
    t.Pick(255);
    CHECK(Within(3s, [&] { return t.camera.Middle() == 235; }));
    t.Click(QStringLiteral("Stop camera"));
    CHECK(Within(3s, [&] { return !t.camera.Open() && t.camera.Middle() == 16; }));
    CHECK(t.Says(QStringLiteral("Showing a window\nThe camera is stopped.")));
    t.Click(QStringLiteral("Start camera"));
    CHECK(Within(3s, [&] { return t.camera.Open() && t.camera.Middle() == 235; }));
    CHECK(t.Says(QStringLiteral("Showing a window")));
    CHECK_EQ(t.portal.Count(QStringLiteral("CreateSession")), 1); // No other dialog.
}

TEST(a_pick_starts_a_stopped_camera)
{
    Test t;
    t.Click(QStringLiteral("Stop camera"));
    CHECK(Within(3s, [&] { return !t.camera.Open(); }));
    t.Pick(255);
    CHECK(Within(3s, [&] { return t.camera.Open(); }));
}

TEST(after_a_restart_the_resolution_is_kept_and_the_source_is_not)
{
    {
        Test t;
        t.Pick(255);
        t.ClickSize(QStringLiteral("1920 x 1080"));
        CHECK(Within(3s, [&] { return t.camera.Now() == k1080; }));
        t.Click(QStringLiteral("Quit"));
        CHECK(t.quit);
        CHECK(!t.camera.Open());
    }
    Test t(true);
    CHECK(t.camera.Now() == k1080);
    CHECK_EQ(t.Items(t.Item(QStringLiteral("Resolution"))->menu()).join(QStringLiteral("; ")).toStdString(),
             std::string("1280 x 720; 1920 x 1080*"));
    CHECK(t.Says(kNoSource));
    CHECK_EQ(t.portal.Count(QStringLiteral("CreateSession")), 0);
    CHECK(t.Middle() == QColor(0, 0, 0));
    QSettings settings(QStringLiteral("DeskCam"), QLatin1String(kTestInstance.settings));
    CHECK_EQ(settings.allKeys().join(QLatin1Char(';')).toStdString(), std::string("Height")); // Nothing else is stored.
}

TEST(settings_that_make_no_sense_are_the_first_size)
{
    { Test t; }
    QSettings(QStringLiteral("DeskCam"), QLatin1String(kTestInstance.settings)).setValue(QStringLiteral("Height"), QStringLiteral("many"));
    Test t(true);
    CHECK(t.camera.Now() == k720);
}

TEST(a_size_that_has_to_wait_is_said)
{
    Test t;
    t.camera.SetRead(true);
    t.Pick(255);
    t.ClickSize(QStringLiteral("1920 x 1080"));
    CHECK(t.Says(QStringLiteral("Showing a window\nThe camera changes to 1920 x 1080 when the app stops using it.")));
    t.camera.SetRead(false);
    CHECK(t.Says(QStringLiteral("Showing a window")));
    CHECK(t.camera.Now() == k1080);
}

TEST(a_source_that_is_gone_is_black_with_a_message_and_a_notification)
{
    Test t;
    t.camera.SetRead(true);
    t.Pick(255);
    CHECK(Within(3s, [&] { return t.camera.Middle() == 235; }));
    t.window.reset();
    CHECK(t.Says(kWindowGone));
    CHECK(Within(3s, [&] { return t.camera.Middle() == 16 && t.Middle() == QColor(0, 0, 0); }));
    CHECK_EQ(t.Items().first().toStdString(), "(" + kWindowGone.toStdString() + ")");
    CHECK(Within(3s, [&] { return !t.notifications.shown.isEmpty(); }));
    CHECK_EQ(t.notifications.shown.join(QLatin1Char(';')).toStdString(), "The source is gone: " + kWindowGone.toStdString());
    t.window = std::make_unique<MadeUpScreen>(Size{ 64, 36 }, false);
    t.Pick(255); // Which also takes the message away.
}

TEST(a_cancelled_dialog_changes_nothing)
{
    Test t;
    t.Pick(255);
    t.portal.user = MadeUpPortal::User::Cancels;
    t.Button(kChoose)->click();
    CHECK(Within(3s, [&] { return t.portal.Count(QStringLiteral("Close session")) == 1; }));
    CHECK(t.Says(QStringLiteral("Showing a window")));
    CHECK(t.notifications.shown.isEmpty());
}

TEST(a_dialog_that_does_not_open_is_a_message)
{
    Test t;
    t.portal.screenCast = false;
    t.Click(kChoose);
    CHECK(t.Says(QStringLiteral("This desktop does not let DeskCam show a window or monitor.")));
}

TEST(without_the_camera_it_says_what_to_run_and_shows_the_source_all_the_same)
{
    Test t(false, false);
    CHECK(t.Says(kNoSource + QStringLiteral("\nThe camera is not installed.\nRun this, then restart.")));
    CHECK_EQ(t.Items().mid(0, 3).join(QStringLiteral("; ")).toStdString(),
             std::string("(No source. Choose a window or monitor.); (The camera is not installed.); (Run this, then restart.)"));
    t.portal.node = t.window->Node();
    t.Click(kChoose);
    t.Paint(255);
    CHECK(Within(3s, [&] { return t.Middle() == QColor(255, 255, 255); }));
    CHECK_EQ(t.Item(QStringLiteral("Start camera"))->isEnabled(), true);
}

TEST(a_minimised_window_needs_no_picture)
{
    Test t;
    t.Pick(255);
    CHECK(Within(3s, [&] { return t.window->Watched(); }));
    t.app->ItsWindow().showMinimized();
    CHECK(Within(3s, [&] { return !t.window->Watched(); }));
    t.Click(QStringLiteral("Show preview"));
    CHECK(!t.app->ItsWindow().isMinimized());
    CHECK(Within(3s, [&] { return t.window->Watched(); }));
}

TEST(without_a_tray_closing_the_window_quits)
{
    Test t;
    t.Pick(255);
    t.app->ItsWindow().close();
    CHECK(Within(3s, [&] { return t.quit; }));
    CHECK(!t.camera.Open());
    CHECK(Within(3s, [&] { return !t.window->Watched(); }));
}

TEST(after_quit_nothing_goes_on_until_the_program_ends)
{
    Test t;
    t.camera.SetRead(true);
    t.Pick(255);
    t.Click(QStringLiteral("About DeskCam"));
    t.Click(QStringLiteral("Quit"));
    CHECK(t.quit);
    Within(200ms, [] { return false; }); // The next picture of the window would be due.
    CHECK(!t.app->ItsWindow().isVisible());
    CHECK_EQ(t.camera.Middle(), 16);
    CHECK(!t.camera.Open());
    for (const QWidget* const w : QApplication::topLevelWidgets()) CHECK(!w->isVisible());
}

TEST(about_has_the_words_of_the_document)
{
    QFile file(QStringLiteral(DESKCAM_ABOUT));
    CHECK(file.open(QIODevice::ReadOnly));
    const QStringList document = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    const auto part = [&](const QString& name) { return document.value(document.indexOf(QStringLiteral("## ") + name) + 2); };

    Test t;
    t.Click(QStringLiteral("About DeskCam"));
    t.Click(QStringLiteral("About DeskCam"));
    QStringList words;
    int dialogs = 0;
    for (QWidget* const w : QApplication::topLevelWidgets()) {
        auto* const dialog = qobject_cast<QDialog*>(w);
        if (!dialog || !dialog->isVisible()) continue;
        ++dialogs;
        for (const QLabel* const label : dialog->findChildren<QLabel*>()) words << label->text();
    }
    CHECK_EQ(dialogs, 1);
    CHECK(part(QStringLiteral("Text")).startsWith(QStringLiteral("DeskCam turns ")));
    CHECK(words.contains(part(QStringLiteral("Text"))));
    CHECK(words.contains(QStringLiteral("DeskCam")));
    QFile package(QStringLiteral(DESKCAM_PACKAGE));
    CHECK(package.open(QIODevice::ReadOnly));
    const QString version = QJsonDocument::fromJson(package.readAll()).object().value(QStringLiteral("version")).toString();
    CHECK(!version.isEmpty());
    CHECK(words.contains(QStringLiteral("Version ") + version));
    const QString page = part(QStringLiteral("Link")).mid(1).chopped(1);
    CHECK(page.startsWith(QStringLiteral("https://")));
    CHECK(words.contains(QStringLiteral("<a href=\"%1\">Open the DeskCam page</a>").arg(page)));
}

// Receiving

namespace {
const QString kReceive = QStringLiteral("Receive from my machines"), kAllowed = QStringLiteral("Allowed machines");
const QString kWaiting = QStringLiteral("Waiting for one of your machines");
const QString kReceiving = QStringLiteral("Receiving from test-sender (direct)");
constexpr char kHere[] = "127.0.0.1";

bool Listens() { return Client(kHere).Connected(); }

QDialog* Question()
{
    for (QWidget* const w : QApplication::topLevelWidgets())
        if (auto* const dialog = qobject_cast<QDialog*>(w); dialog && dialog->isVisible())
            for (auto* const button : dialog->findChildren<QPushButton*>())
                if (button->text() == QStringLiteral("Allow")) return dialog;
    return nullptr;
}
void Answer(const QString& button)
{
    CHECK(Within(3s, [] { return Question() != nullptr; }));
    for (auto* const b : Question()->findChildren<QPushButton*>())
        if (b->text() == button) return b->click();
    check::Fail(__FILE__, __LINE__, "the question has no such button");
}

// The test sender as another machine, in a thread of its own.
struct OtherMachine {
    OtherMachine() : thread([this] { reason = SendDrawing(kHere, kFeedPort, stop, [](const std::string&) {}), over = true; }) {}
    ~OtherMachine() { Stop(); }
    void Stop()
    {
        stop = true;
        if (thread.joinable()) thread.join();
    }
    std::atomic<bool> stop = false, over = false;
    std::atomic<int> reason = -2;
    std::thread thread;
};

struct ReceiveTest : Test {
    explicit ReceiveTest(bool allowed = true, bool keepSettings = false, bool installed = true) : Test(keepSettings, installed)
    {
        if (allowed) Machines(QLatin1String(kTestInstance.settings)).Add({ "nTESTSENDER", "1", "test-sender" });
    }
    void SwitchOn()
    {
        Click(kReceive);
        CHECK(Within(3s, [&] { return Line().startsWith(kWaiting); }));
    }
    // The sender's picture: its corner is red.
    bool CameraIsRed()
    {
        return Within(3s, [&] { return std::abs(camera.Corner() - 78) < 4; });
    }
    bool WindowIsRed()
    {
        return Within(3s, [&] {
            QWidget* picture = nullptr;
            for (auto* const w : app->ItsWindow().findChildren<QWidget*>())
                if (w->accessibleName() == QStringLiteral("Preview")) picture = w;
            CHECK(picture);
            const QImage image = picture->grab().toImage();
            const QColor c = image.pixelColor(image.width() * 3 / 8, image.height() / 4);
            return c.red() > 200 && c.green() < 60 && c.blue() < 60;
        });
    }
};
}

TEST(receive_is_off_until_the_switch_and_then_listens)
{
    ReceiveTest t(false);
    CHECK(!t.Item(kReceive)->isChecked());
    CHECK(!Listens());
    t.SwitchOn();
    CHECK(t.Item(kReceive)->isChecked());
    CHECK(Listens());
    t.Click(kReceive);
    CHECK(!t.Item(kReceive)->isChecked());
    CHECK(!Listens());
    CHECK(t.Says(kNoSource));
}

TEST(receive_shows_the_picture_in_the_camera_and_in_the_window)
{
    ReceiveTest t;
    t.camera.SetRead(true);
    t.SwitchOn();
    OtherMachine other;
    CHECK(t.Says(kReceiving));
    CHECK(t.CameraIsRed());
    CHECK(t.WindowIsRed());
    CHECK_EQ(t.Items().first().toStdString(), "(" + kReceiving.toStdString() + ")");

    other.Stop();
    CHECK(t.Says(kWaiting + QStringLiteral("\nBlack: test-sender stopped sending.")));
    CHECK(Within(3s, [&] { return t.camera.Corner() == 16 && t.Middle() == QColor(0, 0, 0); }));
    CHECK(Within(3s, [&] { return !t.notifications.shown.isEmpty(); }));
    CHECK_EQ(t.notifications.shown.join(QLatin1Char(';')).toStdString(),
             std::string("The picture ended: The camera shows black. test-sender stopped sending."));
}

TEST(receive_works_into_the_window_without_the_camera)
{
    ReceiveTest t(true, false, false);
    t.SwitchOn(); // And it listens.
    OtherMachine other;
    CHECK(t.Says(kReceiving + QStringLiteral("\nThe camera is not installed.\nRun this, then restart.")));
    CHECK(t.WindowIsRed());
}

TEST(receive_asks_about_a_new_machine_and_allows_it_once)
{
    ReceiveTest t(false);
    CHECK(!t.Items().contains(kAllowed));
    t.SwitchOn();
    {
        OtherMachine other;
        CHECK(Within(3s, [] { return Question() != nullptr; }));
        CHECK(t.Says(QStringLiteral("test-sender asks to send its picture")));
        CHECK_EQ(Question()->findChild<QLabel*>()->text().toStdString(), std::string("Let test-sender send its picture to this computer?"));
        CHECK(Within(3s, [&] { return !t.notifications.shown.isEmpty(); }));
        CHECK_EQ(t.notifications.shown.first().toStdString(),
                 std::string("A machine asks to send its picture: Allow or refuse test-sender in the window of DeskCam."));
        Answer(QStringLiteral("Allow"));
        CHECK(t.Says(kReceiving));
        CHECK(!Question());
    }
    CHECK(Within(3s, [&] { return t.Line().startsWith(kWaiting); }));
    CHECK(t.Items().contains(kAllowed));
    {
        OtherMachine other;
        CHECK(t.Says(kReceiving));
        CHECK(!Question());
    }
    // In both menus, and it can be taken away while Receive is off.
    t.Click(kReceive);
    auto* const button = t.Button(QStringLiteral("Menu"))->menu();
    CHECK_EQ(t.Items(t.Item(kAllowed, button)->menu()).join(QLatin1Char(';')).toStdString(), std::string("Remove test-sender"));
    t.Item(QStringLiteral("Remove test-sender"), t.Item(kAllowed)->menu())->trigger();
    CHECK(Within(3s, [&] { return !t.Items().contains(kAllowed) && !t.Items(button).contains(kAllowed); }));
    CHECK(Machines(QLatin1String(kTestInstance.settings)).All().empty());
}

TEST(receive_takes_everything_but_the_button_allow_for_a_refusal)
{
    for (const int key : { int(Qt::Key_Return), int(Qt::Key_Space), int(Qt::Key_Escape), 0 }) {
        ReceiveTest t(false);
        t.SwitchOn();
        OtherMachine other;
        CHECK(Within(3s, [] { return Question() != nullptr; }));
        if (key) {
            const QPointer<QWidget> focused = Question()->focusWidget() ? Question()->focusWidget() : Question();
            for (const auto type : { QEvent::KeyPress, QEvent::KeyRelease }) {
                QKeyEvent event(type, key, Qt::NoModifier);
                if (focused) QCoreApplication::sendEvent(focused, &event);
            }
        } else {
            Question()->close();
        }
        CHECK(Within(3s, [&] { return other.over.load(); }));
        CHECK_EQ(other.reason.load(), 3);
        CHECK(t.Says(kWaiting + QStringLiteral("\nBlack: You refused test-sender.")));
        CHECK(!Question());
        CHECK(!t.Items().contains(kAllowed));
        OtherMachine again;
        CHECK(Within(3s, [&] { return again.over.load(); }));
        CHECK_EQ(again.reason.load(), 3);
        CHECK(!Question());
    }
}

TEST(receive_takes_the_question_back_when_nobody_waits_for_it)
{
    ReceiveTest t(false);
    t.SwitchOn();
    {
        Client gone(kHere);
        gone.Send(HelloMessage());
        CHECK(Within(3s, [] { return Question() != nullptr; }));
    }
    CHECK(Within(3s, [] { return !Question(); }));
    OtherMachine other;
    CHECK(Within(3s, [] { return Question() != nullptr; }));
    t.Click(kReceive);
    CHECK(!Question());
    CHECK(Within(3s, [&] { return other.over.load(); }));
    CHECK_EQ(other.reason.load(), 1);
}

TEST(receive_ends_for_a_machine_that_is_removed)
{
    ReceiveTest t;
    t.SwitchOn();
    OtherMachine other;
    CHECK(t.Says(kReceiving));
    t.Item(QStringLiteral("Remove test-sender"), t.Item(kAllowed)->menu())->trigger();
    CHECK(Within(3s, [&] { return other.over.load(); }));
    CHECK_EQ(other.reason.load(), 3);
    CHECK(t.Says(kWaiting + QStringLiteral("\nBlack: You removed test-sender.")));
    CHECK(!t.Items().contains(kAllowed));
}

TEST(receive_asks_for_pictures_only_while_somebody_looks)
{
    ReceiveTest t;
    t.app->ItsWindow().showMinimized();
    t.SwitchOn();
    OtherMachine other;
    CHECK(t.Says(QStringLiteral("Connected to test-sender (direct)\nNo app uses the camera, and the window is not shown")));
    t.camera.SetRead(true);
    CHECK(t.Says(kReceiving));
    CHECK(t.CameraIsRed());
    t.camera.SetRead(false);
    CHECK(Within(3s, [&] { return t.Line().startsWith(QStringLiteral("Connected to test-sender")); }));
    t.Click(QStringLiteral("Show preview"));
    CHECK(t.Says(kReceiving));
    CHECK(t.WindowIsRed());
}

TEST(receive_has_the_size_of_the_camera)
{
    ReceiveTest t;
    t.SwitchOn();
    OtherMachine other;
    CHECK(t.WindowIsRed());
    t.ClickSize(QStringLiteral("1920 x 1080"));
    CHECK(Within(3s, [&] { return t.camera.Now() == k1080; }));
    t.camera.SetRead(true);
    CHECK(t.CameraIsRed()); // Which looks at a place of the larger picture.
    t.ClickSize(QStringLiteral("1280 x 720"));
    CHECK(t.Says(kReceiving + QStringLiteral("\nThe camera changes to 1280 x 720 when the app stops using it.")));
    CHECK(t.CameraIsRed());
}

TEST(receive_rests_the_source_and_brings_it_back)
{
    ReceiveTest t;
    t.camera.SetRead(true);
    t.Pick(255);
    CHECK(Within(3s, [&] { return t.camera.Middle() == 235; }));
    t.SwitchOn();
    CHECK(Within(3s, [&] { return t.camera.Middle() == 16; })); // Never the own source while it waits.
    CHECK(Within(3s, [&] { return !t.window->Watched(); }));
    t.Click(kReceive);
    CHECK(t.Says(QStringLiteral("Showing a window")));
    CHECK(Within(3s, [&] { return t.camera.Middle() == 235; }));
    CHECK_EQ(t.portal.Count(QStringLiteral("CreateSession")), 1);
}

TEST(a_pick_switches_receive_off_and_a_cancel_does_not)
{
    ReceiveTest t;
    t.camera.SetRead(true);
    t.SwitchOn();
    t.portal.user = MadeUpPortal::User::Cancels;
    t.Click(kChoose);
    CHECK(Within(3s, [&] { return t.portal.Count(QStringLiteral("Close session")) == 1; }));
    CHECK(t.Item(kReceive)->isChecked());
    CHECK(t.Says(kWaiting));
    t.portal.user = MadeUpPortal::User::Shares;
    t.Pick(255);
    CHECK(!t.Item(kReceive)->isChecked());
    CHECK(!Listens());
    CHECK(Within(3s, [&] { return t.camera.Middle() == 235; }));
}

TEST(receive_and_a_chosen_camera_take_the_place_of_each_other)
{
    ReceiveTest t;
    t.camera.SetRead(true);
    MadeUpWebcam camera;
    t.ClickCamera(QStringLiteral("Made-up camera"));
    CHECK(Within(4s, [&] { return t.camera.Middle() == 235; }));
    t.SwitchOn();
    CHECK(Within(3s, [&] { return t.camera.Middle() == 16; }));
    CHECK(Within(5s, [&] { return !camera.On(); })); // Its light is off.
    {
        OtherMachine other;
        CHECK(t.Says(kReceiving));
        CHECK(t.CameraIsRed());
        t.Item(QStringLiteral("Made-up camera"), t.Cameras())->trigger(); // It still has its mark.
        CHECK(t.Says(QStringLiteral("Showing Made-up camera")));
        CHECK(!t.Item(kReceive)->isChecked());
        CHECK(!Listens());
        CHECK(Within(3s, [&] { return other.over.load(); }));
        CHECK_EQ(other.reason.load(), 1);
    }
    CHECK(Within(4s, [&] { return camera.On() && t.camera.Middle() == 235 && t.camera.Corner() == 235; }));
    t.SwitchOn();
    t.Click(kReceive); // Off by its own item: the camera is the source as before.
    CHECK(Within(4s, [&] { return camera.On() && t.camera.Middle() == 235; }));
}

TEST(receive_starts_a_stopped_camera)
{
    ReceiveTest t;
    t.Click(QStringLiteral("Stop camera"));
    CHECK(Within(3s, [&] { return !t.camera.Open(); }));
    t.SwitchOn();
    CHECK(Within(3s, [&] { return t.camera.Open(); }));
}

TEST(receive_is_off_after_a_restart_and_the_machine_is_kept)
{
    {
        ReceiveTest t;
        t.SwitchOn();
        OtherMachine other;
        CHECK(t.Says(kReceiving));
        t.Click(QStringLiteral("Quit"));
        CHECK(t.quit);
        CHECK(Within(3s, [&] { return other.over.load(); }));
        CHECK_EQ(other.reason.load(), 1);
    }
    ReceiveTest t(false, true);
    CHECK(!t.Item(kReceive)->isChecked());
    CHECK(!Listens());
    CHECK(t.Says(kNoSource));
    CHECK_EQ(t.Items(t.Item(kAllowed)->menu()).join(QLatin1Char(';')).toStdString(), std::string("Remove test-sender"));
    QSettings settings(QStringLiteral("DeskCam"), QLatin1String(kTestInstance.settings));
    for (const auto& key : settings.allKeys()) CHECK(key.startsWith(QStringLiteral("AllowedMachines/"))); // Not the switch.
}

TEST(receive_without_tailscale_says_so_and_goes_on_when_it_is_there)
{
    ReceiveTest t;
    QFile none(QString::fromStdString(NoTailscaleFile()));
    CHECK(none.open(QIODevice::WriteOnly));
    t.Click(kReceive);
    CHECK(t.Says(QStringLiteral("Cannot receive now\nBlack: Tailscale is not running or not connected.")));
    CHECK(!Listens());
    CHECK(none.remove());
    CHECK(Within(5s, [&] { return t.Line() == kWaiting; }));
    CHECK(Listens());
}

TEST(receive_says_goodbye_before_the_computer_sleeps)
{
    MadeUpLogin login;
    ReceiveTest t;
    CHECK(Within(200ms, [&] { return login.asked == 0; }));
    t.SwitchOn();
    CHECK(Within(3s, [&] { return login.Holds(); }));
    CHECK_EQ(login.words.toStdString(), std::string("sleep DeskCam delay"));
    {
        OtherMachine other;
        CHECK(t.Says(kReceiving));
        login.Sleep(true);
        CHECK(Within(3s, [&] { return !login.Holds(); })); // Now it may sleep.
        CHECK(Within(3s, [&] { return other.over.load(); }));
        CHECK_EQ(other.reason.load(), 9);
        CHECK(t.Says(kWaiting + QStringLiteral("\nBlack: This computer went to sleep.")));
    }
    login.Sleep(false);
    CHECK(Within(3s, [&] { return login.Holds(); }));
    OtherMachine other;
    CHECK(t.Says(kReceiving));
    t.Click(kReceive);
    CHECK(Within(3s, [&] { return !login.Holds(); }));
}

// The program itself, as a process.
struct Program : QProcess {
    explicit Program(const QStringList& arguments)
    {
        setProcessChannelMode(QProcess::ForwardedChannels);
        start(QStringLiteral(DESKCAM), arguments);
        CHECK(waitForStarted());
    }
    ~Program() override
    {
        kill();
        waitForFinished();
    }
    bool Ends(std::chrono::milliseconds time)
    {
        return Within(time, [&] { return state() == QProcess::NotRunning; }) && exitStatus() == QProcess::NormalExit && !exitCode();
    }
};

bool Runs(const Instance& instance)
{
    return QDBusConnection::sessionBus().interface()->isServiceRegistered(QLatin1String(instance.service));
}

TEST(a_second_start_ends_and_the_first_goes_on)
{
    const QStringList testCopy{ QLatin1String(kTestCopyOption) };
    Program first(testCopy);
    CHECK(Within(5s, [] { return Runs(kTestInstance); }));
    Program second(testCopy); // At once, while the first may not listen yet.
    CHECK(second.Ends(6s));
    Program third(testCopy);
    CHECK(third.Ends(6s));
    CHECK_EQ(int(first.state()), int(QProcess::Running));

    // The test copy and the DeskCam that a person uses do not know of each other. This one is alone on this bus.
    CHECK(!Runs(kNormalInstance));
    Program normal({});
    CHECK(Within(5s, [] { return Runs(kNormalInstance); }));
    CHECK_EQ(int(first.state()), int(QProcess::Running));
    CHECK_EQ(int(normal.state()), int(QProcess::Running));
}

TEST(without_a_message_bus_it_says_so)
{
    QProcess alone;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), QStringLiteral("unix:path=/nowhere"));
    alone.setProcessEnvironment(environment);
    alone.start(QStringLiteral(DESKCAM), { QLatin1String(kTestCopyOption) });
    CHECK(Within(5s, [&] { return alone.state() == QProcess::NotRunning; }));
    CHECK_EQ(alone.exitCode(), 1);
    CHECK(alone.readAllStandardError().contains("DeskCam cannot start"));
}

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("DBUS_SYSTEM_BUS_ADDRESS", qgetenv("DBUS_SESSION_BUS_ADDRESS")); // Where MadeUpLogin is.
    QApplication qt(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    return check::RunAll(argc > 1 ? argv[1] : "");
}
