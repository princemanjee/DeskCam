// Picking a window or monitor, with a made-up portal and made-up screens. Needs a message bus and a running PipeWire
// (linux/tests/session.sh).
#include "../../tests/check.h"
#include "busy_wait.h"
#include "made_up_portal.h"
#include "made_up_screen.h"
#include "screen_source.h"

#include <QCoreApplication>
#include <chrono>
#include <cstring>

using namespace deskcam;
using namespace std::chrono_literals;

namespace {
const char* const kWindowGone = "The window was closed or is no longer shared. Choose another source.";
const char* const kMonitorGone = "The monitor is gone or no longer shared. Choose another source.";
const char* const kNoPortal = "This desktop does not let DeskCam show a window or monitor.";
const char* const kBroken = "The desktop's dialog for windows and monitors does not work.";

template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    for (const auto end = std::chrono::steady_clock::now() + time; !done();) {
        if (std::chrono::steady_clock::now() > end) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // As the app's own loop does.
    }
    return true;
}

void Wait(std::chrono::milliseconds time) { Within(time, [] { return false; }); }

// A source, with everything that it said.
struct Shown {
    Shown()
    {
        QObject::connect(&source, &ScreenSource::shown, [this] { said += "shown;"; });
        QObject::connect(&source, &ScreenSource::cancelled, [this] { said += "cancelled;"; });
        QObject::connect(&source, &ScreenSource::failed, [this](const QString& why) { said += "failed: " + why.toStdString() + ";"; });
        QObject::connect(&source, &ScreenSource::ended, [this](const QString& why) { said += "ended: " + why.toStdString() + ";"; });
        source.SetNeeded(true);
    }

    std::string Said()
    {
        Within(kBusy, [&] { return !said.empty(); });
        return std::exchange(said, {});
    }

    int Colour() const
    {
        const auto image = source.Newest();
        return image ? image->bgra[0] : -1;
    }

    std::string said;
    ScreenSource source;
};

struct Window {
    // One new picture, all of this colour.
    void Paint(uint8_t colour)
    {
        CHECK(Within(kBusy, [&] { return screen->Watched(); }));
        CHECK(screen->Show([&](uint8_t* bgra, uint32_t stride) {
            std::memset(bgra, colour, size_t(stride) * 48);
            for (uint32_t i = 3; i < stride * 48; i += 4) bgra[i] = 255;
        }));
    }

    std::unique_ptr<MadeUpScreen> screen = std::make_unique<MadeUpScreen>(Size{ 64, 48 });
};

void Pick(MadeUpPortal& portal, Shown& shown, Window& window, uint8_t colour)
{
    portal.user = MadeUpPortal::User::Shares;
    portal.node = window.screen->Node();
    shown.source.Choose();
    window.Paint(colour);
    CHECK_EQ(shown.Said(), std::string("shown;"));
    CHECK_EQ(shown.Colour(), int(colour));
}
}

TEST(a_picked_window_is_shown)
{
    MadeUpPortal portal;
    Shown shown;
    Window window;
    CHECK(!shown.source.Newest());
    portal.node = window.screen->Node();
    shown.source.Choose(QStringLiteral("wayland:abc"));
    window.Paint(77);
    CHECK_EQ(shown.Said(), std::string("shown;"));
    CHECK_EQ(shown.Colour(), 77);
    CHECK(shown.source.Newest()->size == (Size{ 64, 48 }));
    window.Paint(78);
    CHECK(Within(kBusy, [&] { return shown.Colour() == 78; }));
    // Windows and monitors, one of them, the pointer in the picture, and nothing that outlives this session.
    CHECK_EQ(portal.calls.join(QStringLiteral("; ")).toStdString(),
             std::string("Register \"io.github.princemanjee.deskcam\"; CreateSession; "
                         "SelectSources cursor_mode=2 multiple=false types=3; Start \"wayland:abc\"; OpenPipeWireRemote"));
}

TEST(a_desktop_that_can_do_less_is_asked_for_less)
{
    MadeUpPortal portal;
    portal.kinds = 1, portal.pointers = 1, portal.kind = 1, portal.registry = false;
    Shown shown;
    Window monitor;
    Pick(portal, shown, monitor, 50);
    CHECK_EQ(portal.Count(QStringLiteral("SelectSources multiple=false types=1")), 1);
}

TEST(the_serial_number_is_used_where_there_is_one)
{
    MadeUpPortal portal;
    Shown shown;
    Window window, other;
    portal.node = other.screen->Node(), portal.serial = window.screen->Serial();
    shown.source.Choose();
    window.Paint(9);
    CHECK_EQ(shown.Said(), std::string("shown;"));
    CHECK_EQ(shown.Colour(), 9);
}

TEST(cancel_and_the_source_of_before_goes_on)
{
    MadeUpPortal portal;
    Shown shown;
    portal.user = MadeUpPortal::User::Cancels;
    shown.source.Choose();
    CHECK_EQ(shown.Said(), std::string("cancelled;"));
    CHECK(!shown.source.Newest());

    Window window;
    Pick(portal, shown, window, 10);
    portal.calls.clear();
    portal.user = MadeUpPortal::User::Cancels;
    shown.source.Choose();
    CHECK_EQ(shown.Said(), std::string("cancelled;"));
    CHECK_EQ(shown.Colour(), 10);
    window.Paint(11);
    CHECK(Within(kBusy, [&] { return shown.Colour() == 11; }));
    // That of the dialog, not the one that is shown.
    CHECK(Within(kBusy, [&] { return portal.Count(QStringLiteral("Close session")) == 1; }));
}

TEST(another_source_takes_over_with_its_first_picture)
{
    MadeUpPortal portal;
    Shown shown;
    Window first, second;
    Pick(portal, shown, first, 20);
    portal.node = second.screen->Node();
    shown.source.Choose();
    CHECK(Within(kBusy, [&] { return second.screen->Watched(); }));
    Wait(200ms);
    CHECK_EQ(shown.Colour(), 20);
    first.Paint(21); // It is not even still.
    CHECK(Within(kBusy, [&] { return shown.Colour() == 21; }));
    CHECK_EQ(portal.Count(QStringLiteral("Close session")), 0);
    CHECK_EQ(shown.said, std::string());

    second.Paint(30);
    CHECK_EQ(shown.Said(), std::string("shown;"));
    CHECK_EQ(shown.Colour(), 30);
    CHECK(Within(kBusy, [&] { return portal.Count(QStringLiteral("Close session")) == 1 && !first.screen->Watched(); }));
    CHECK_EQ(shown.Colour(), 30);
}

TEST(a_closed_window_is_black_with_a_message)
{
    for (const uint kind : { 2u, 1u }) {
        MadeUpPortal portal;
        portal.kind = kind;
        Shown shown;
        Window window;
        Pick(portal, shown, window, 40);
        window.screen.reset();
        CHECK_EQ(shown.Said(), std::string("ended: ") + (kind == 2 ? kWindowGone : kMonitorGone) + ";");
        CHECK(!shown.source.Newest());
        Window next;
        Pick(portal, shown, next, 41);
    }
}

TEST(stop_sharing_is_black_with_a_message)
{
    MadeUpPortal portal;
    Shown shown;
    Window window;
    Pick(portal, shown, window, 40);
    portal.StopSharing();
    CHECK_EQ(shown.Said(), std::string("ended: ") + kWindowGone + ";");
    CHECK(!shown.source.Newest());
    window.screen.reset(); // And the message comes once.
    Wait(200ms);
    CHECK_EQ(shown.said, std::string());
}

TEST(a_new_source_that_is_gone_at_once_changes_nothing)
{
    MadeUpPortal portal;
    Shown shown;
    Window first, second;
    Pick(portal, shown, first, 20);
    portal.node = second.screen->Node();
    shown.source.Choose();
    CHECK(Within(kBusy, [&] { return second.screen->Watched(); }));
    second.screen.reset();
    CHECK_EQ(shown.Said(), std::string("failed: The new source gave no picture.;"));
    CHECK_EQ(shown.Colour(), 20);
    first.Paint(21);
    CHECK(Within(kBusy, [&] { return shown.Colour() == 21; }));
}

TEST(while_nobody_needs_it_the_desktop_makes_no_picture)
{
    MadeUpPortal portal;
    Shown shown;
    Window window;
    Pick(portal, shown, window, 50);
    shown.source.SetNeeded(false);
    CHECK(Within(kBusy, [&] { return !window.screen->Watched(); }));
    CHECK_EQ(shown.Colour(), 50);

    // Another one is on for its first picture only.
    Window next;
    Pick(portal, shown, next, 60);
    CHECK(Within(kBusy, [&] { return !next.screen->Watched(); }));
    CHECK_EQ(shown.Colour(), 60);

    const int dialogs = portal.Count(QStringLiteral("CreateSession"));
    shown.source.SetNeeded(true);
    next.Paint(61);
    CHECK(Within(kBusy, [&] { return shown.Colour() == 61; }));
    CHECK_EQ(portal.Count(QStringLiteral("CreateSession")), dialogs); // No new dialog.
}

TEST(one_dialog_at_a_time)
{
    MadeUpPortal portal;
    Shown shown;
    portal.user = MadeUpPortal::User::NeverAnswers;
    shown.source.Choose();
    shown.source.Choose();
    CHECK(Within(kBusy, [&] { return portal.Count(QStringLiteral("Start \"\"")) == 1; }));
    shown.source.Choose();
    Wait(100ms);
    CHECK_EQ(portal.Count(QStringLiteral("CreateSession")), 1);
}

TEST(an_open_dialog_goes_away_with_deskcam)
{
    MadeUpPortal portal;
    portal.user = MadeUpPortal::User::NeverAnswers;
    {
        Shown shown;
        shown.source.Choose();
        CHECK(Within(kBusy, [&] { return portal.Count(QStringLiteral("Start \"\"")) == 1; }));
        Wait(50ms);
    }
    CHECK(Within(kBusy, [&] { return portal.Count(QStringLiteral("Close dialog")) == 1 && portal.Count(QStringLiteral("Close session")) == 1; }));
}

TEST(a_desktop_without_the_dialog_is_a_message)
{
    Shown shown;
    shown.source.Choose();
    CHECK_EQ(shown.Said(), std::string("failed: ") + kNoPortal + ";");
    MadeUpPortal portal;
    portal.screenCast = false;
    shown.source.Choose();
    CHECK_EQ(shown.Said(), std::string("failed: ") + kNoPortal + ";");
    portal.screenCast = true, portal.kinds = 4;
    shown.source.Choose();
    CHECK_EQ(shown.Said(), std::string("failed: ") + kNoPortal + ";");
    portal.kinds = 7;
    Window window;
    Pick(portal, shown, window, 5); // And it can be tried again.
}

TEST(a_dialog_that_breaks_changes_nothing)
{
    auto portal = std::make_unique<MadeUpPortal>();
    Shown shown;
    Window window;
    Pick(*portal, shown, window, 70);
    portal->user = MadeUpPortal::User::IsTurnedAway;
    shown.source.Choose();
    CHECK_EQ(shown.Said(), std::string("failed: ") + kBroken + ";");
    portal->user = MadeUpPortal::User::NeverAnswers;
    shown.source.Choose();
    CHECK(Within(kBusy, [&] { return portal->Count(QStringLiteral("Start \"\"")) == 3; }));
    portal->StopSharing(); // The session of the dialog.
    CHECK_EQ(shown.Said(), std::string("failed: ") + kBroken + ";");
    CHECK_EQ(shown.Colour(), 70);
    window.Paint(71);
    CHECK(Within(kBusy, [&] { return shown.Colour() == 71; }));
}

TEST(a_portal_that_crashes_is_a_message_and_not_an_endless_wait)
{
    auto portal = std::make_unique<MadeUpPortal>();
    portal->user = MadeUpPortal::User::NeverAnswers;
    Shown shown;
    shown.source.Choose();
    CHECK(Within(kBusy, [&] { return portal->Count(QStringLiteral("Start \"\"")) == 1; }));
    portal.reset();
    CHECK_EQ(shown.Said(), std::string("failed: ") + kBroken + ";");
    MadeUpPortal again;
    Window window;
    Pick(again, shown, window, 5);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    return check::RunAll(argc > 1 ? argv[1] : "");
}
