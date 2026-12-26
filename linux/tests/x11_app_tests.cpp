// The whole app on an X11 desktop that nobody sees: its real menu, list and window, a real X server with a real window
// manager, and a made-up camera. Needs linux/tests/x11.sh.
#include "../../tests/check.h"
#include "busy_wait.h"
#include "made_up_camera.h"
#include "made_up_webcam.h"
#include "menu.h"
#include "x11_window.h"

#include <QApplication>
#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>

using namespace deskcam;
using namespace std::chrono_literals;

namespace {
const QString kChoose = QStringLiteral("Choose window or monitor..."), kHide = QStringLiteral("Hide title bar"),
              kUse = QStringLiteral("Use this source"), kWindow = QStringLiteral("Showing a window"),
              kNoSource = QStringLiteral("No source. Choose a window or monitor.");
constexpr int kWhite = 235, kBlack = 16;
QString pictures; // The folder for screenshots, or empty.

template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    for (const auto end = std::chrono::steady_clock::now() + time; !done();) {
        if (std::chrono::steady_clock::now() > end) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return true;
}

// Fills a picture of 16:9 exactly, all white.
XWindow White(const std::string& title = "White window", int top = 100)
{
    return XWindow({ .x = 700, .y = top, .size = { 640, 360 }, .title = title, .plain = 0xffffff });
}

struct Test {
    explicit Test(bool keepSettings = false)
    {
        if (!keepSettings) QSettings(QStringLiteral("DeskCam"), QLatin1String(kTestInstance.settings)).clear();
        app = std::make_unique<App>(kTestInstance, camera.Opener());
        CHECK(Within(kBusy, [&] { return camera.Open(); }));
        camera.SetRead(true);
    }
    QAction* Item(const QString& text)
    {
        for (QAction* a : app->Menu().actions())
            if (a->text() == text && a->isVisible()) return a;
        check::Fail(__FILE__, __LINE__, "the menu has no " + text.toStdString());
    }
    bool Says(const QString& line)
    {
        return Within(kBusy, [&] { return app->ItsWindow().findChild<QLabel*>()->text() == line; });
    }

    // Our list, when it is open.
    QDialog* Dialog()
    {
        for (QWidget* const w : QApplication::topLevelWidgets())
            if (auto* const dialog = qobject_cast<QDialog*>(w); dialog && dialog->isVisible()) return dialog;
        return nullptr;
    }
    QListWidget* List()
    {
        QDialog* const dialog = Dialog();
        CHECK(dialog);
        return dialog->findChild<QListWidget*>();
    }
    QPushButton* Button(const QString& text)
    {
        for (auto* const b : Dialog()->findChildren<QPushButton*>())
            if (b->text().remove(QLatin1Char('&')) == text) return b;
        check::Fail(__FILE__, __LINE__, "no such button");
    }
    std::string Names()
    {
        std::string names;
        for (int i = 0; i < List()->count(); ++i) names += List()->item(i)->text().toStdString() + "; ";
        return names;
    }
    void Select(const QString& title)
    {
        CHECK(Within(kBusy, [&] { return !List()->findItems(title, Qt::MatchExactly).isEmpty(); }));
        List()->setCurrentItem(List()->findItems(title, Qt::MatchExactly).first());
    }
    // The middle of the preview in the list.
    int Preview()
    {
        for (auto* const w : Dialog()->findChildren<QWidget*>())
            if (w->accessibleName() == QStringLiteral("Preview")) {
                const QImage image = w->grab().toImage();
                return qGray(image.pixel(image.width() / 2, image.height() / 2));
            }
        return -1;
    }
    void Pick(const QString& title)
    {
        Item(kChoose)->trigger();
        Select(title);
        CHECK(Within(kBusy, [&] { return Preview() == 255; }));
        Button(kUse)->click();
        CHECK(!Dialog());
    }
    // The whole screen, to be looked at by a person.
    void Look(const QString& name)
    {
        if (pictures.isEmpty()) return;
        Within(400ms, [] { return false; });
        CHECK(QGuiApplication::primaryScreen()->grabWindow(0).save(pictures + QLatin1Char('/') + name));
    }

    MadeUpCamera camera;
    std::unique_ptr<App> app;
};
}

TEST(a_window_and_an_installed_camera_take_the_place_of_each_other)
{
    MadeUpWebcam webcam;
    webcam.SetGrey(100);
    XWindow window = White();
    Test t;
    t.Pick(QStringLiteral("White window"));
    CHECK(t.Says(kWindow));
    CHECK(Within(kBusy, [&] { return t.camera.Middle() == kWhite; }));

    QMenu* const cameras = t.Item(QStringLiteral("Choose camera"))->menu();
    CHECK(Within(kBusy, [&] { return cameras->actions().size() == 1 && cameras->actions().first()->isEnabled(); }));
    cameras->actions().first()->trigger();
    CHECK(t.Says(QStringLiteral("Showing Made-up camera")));
    CHECK(Within(kBusy, [&] { return std::abs(t.camera.Middle() - 100) <= 2; }));

    t.Pick(QStringLiteral("White window"));
    CHECK(t.Says(kWindow));
    CHECK(Within(kBusy, [&] { return t.camera.Middle() == kWhite && !webcam.On(); }));
}

TEST(a_window_picked_in_the_list_is_in_the_camera_without_its_bar)
{
    XWindow window = White();
    Test t;
    CHECK(t.Says(kNoSource));
    t.Item(kChoose)->trigger();
    CHECK_EQ(t.Names(), std::string("Monitor screen  (1600 x 1000); White window; ")); // And not our own two.
    CHECK(t.List()->selectedItems().isEmpty());
    CHECK(!t.Button(kUse)->isEnabled());
    t.Select(QStringLiteral("White window"));
    CHECK(Within(kBusy, [&] { return t.Preview() == 255; }));
    t.Look(QStringLiteral("list.png"));
    CHECK_EQ(t.camera.Middle(), kBlack); // Not before it is used.
    t.Button(kUse)->click();
    CHECK(!t.Dialog());
    CHECK(t.Says(kWindow));
    CHECK(Within(kBusy, [&] { return t.camera.Middle() == kWhite && t.camera.Row(0) == kWhite; }));
    t.Look(QStringLiteral("window.png"));

    t.Item(kChoose)->trigger();
    CHECK_EQ(t.List()->currentItem()->text().toStdString(), std::string("White window")); // What is shown now.
}

TEST(a_monitor_is_said_to_be_one)
{
    XWindow window({ .x = 0, .y = 0, .size = { 1600, 100 }, .above = true, .plain = 0xffffff });
    Test t;
    t.Item(kChoose)->trigger();
    t.Select(QStringLiteral("Monitor screen  (1600 x 1000)"));
    t.Button(kUse)->click();
    CHECK(t.Says(QStringLiteral("Showing a monitor")));
    CHECK(Within(kBusy, [&] { return t.camera.Row(2) == kWhite && t.camera.Row(98) == kBlack; }));
}

TEST(hide_title_bar_is_on_and_off_and_remembered)
{
    XWindow window = White();
    {
        Test t;
        CHECK(t.Item(kHide)->isEnabled() && t.Item(kHide)->isChecked());
        t.Pick(QStringLiteral("White window"));
        CHECK(Within(kBusy, [&] { return t.camera.Row(0) == kWhite; }));
        t.Item(kHide)->trigger();
        CHECK(!t.Item(kHide)->isChecked());
        CHECK(Within(kBusy, [&] { return t.camera.Row(2) != kWhite && t.camera.Middle() == kWhite; }));
        t.Look(QStringLiteral("bar.png"));
    }
    {
        Test t(true);
        CHECK(!t.Item(kHide)->isChecked());
        t.Pick(QStringLiteral("White window"));
        CHECK(Within(kBusy, [&] { return t.camera.Row(2) != kWhite && t.camera.Middle() == kWhite; }));
        t.Item(kHide)->trigger();
        CHECK(Within(kBusy, [&] { return t.camera.Row(0) == kWhite && t.camera.Row(2) == kWhite; }));
    }
    Test t(true);
    CHECK(t.Item(kHide)->isChecked());
}

TEST(a_closed_window_is_black_with_a_message)
{
    XWindow window = White();
    Test t;
    t.Pick(QStringLiteral("White window"));
    CHECK(Within(kBusy, [&] { return t.camera.Middle() == kWhite; }));
    window.Close();
    CHECK(t.Says(QStringLiteral("The window was closed. Choose another source.")));
    CHECK(Within(kBusy, [&] { return t.camera.Middle() == kBlack; }));
    XWindow another = White("Another window");
    t.Pick(QStringLiteral("Another window"));
    CHECK(t.Says(kWindow));
}

TEST(cancel_keeps_the_source)
{
    XWindow window = White();
    XWindow other({ .title = "Other", .plain = 0x101010 });
    Test t;
    t.Pick(QStringLiteral("White window"));
    CHECK(Within(kBusy, [&] { return t.camera.Middle() == kWhite; }));
    t.Item(kChoose)->trigger();
    t.Select(QStringLiteral("Other"));
    t.Button(QStringLiteral("Cancel"))->click();
    CHECK(!t.Dialog());
    CHECK(t.Says(kWindow));
    Within(300ms, [] { return false; });
    CHECK_EQ(t.camera.Middle(), kWhite);
}

TEST(the_list_follows_the_desktop)
{
    XWindow window = White();
    Test t;
    t.Item(kChoose)->trigger();
    t.Item(kChoose)->trigger(); // It is open already.
    int open = 0;
    for (const QWidget* const w : QApplication::topLevelWidgets()) open += qobject_cast<const QDialog*>(w) && w->isVisible();
    CHECK_EQ(open, 1);
    t.Select(QStringLiteral("White window"));
    {
        XWindow later = White("Later", 550);
        CHECK(Within(kBusy, [&] { return t.List()->count() == 3; }));
        CHECK_EQ(t.List()->currentItem()->text().toStdString(), std::string("White window")); // Still that one.
        t.Select(QStringLiteral("Later"));
        CHECK(Within(kBusy, [&] { return t.Button(kUse)->isEnabled(); }));
    }
    CHECK(Within(kBusy, [&] { return t.List()->count() == 2; }));
    CHECK(t.List()->selectedItems().isEmpty());
    CHECK(!t.Button(kUse)->isEnabled());
}

TEST(enter_uses_the_selected_one)
{
    XWindow window = White();
    Test t;
    t.Item(kChoose)->trigger();
    t.Select(QStringLiteral("White window"));
    CHECK(Within(kBusy, [&] { return t.Preview() == 255; }));
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(t.List(), &enter);
    CHECK(!t.Dialog());
    CHECK(t.Says(kWindow));
}

int main(int argc, char** argv)
{
    QApplication qt(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    CHECK_EQ(QGuiApplication::platformName().toStdString(), std::string("xcb"));
    WaitForManager();
    if (argc > 2) pictures = QString::fromLocal8Bit(argv[2]);
    return check::RunAll(argc > 1 ? argv[1] : "");
}
