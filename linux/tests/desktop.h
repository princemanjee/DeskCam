// A real window on the invisible GNOME of the virtual machine, and the user in front of the desktop's dialog. For
// gnome_tests and desktop_tests.
#pragma once
#include "composer.h"

#include <QCoreApplication>
#include <QProcess>
#include <chrono>
#include <stdexcept>

namespace deskcam {

inline QString folder; // Of window.js, dialog.js and the others.
inline const QString kTitle = QStringLiteral("DeskCam test window");

inline bool OnPlasma() { return qgetenv("XDG_CURRENT_DESKTOP") == "KDE"; }
// Who answers this desktop's own dialog for sharing the screen.
inline QString Dialog() { return OnPlasma() ? QStringLiteral("../plasma/dialog.js") : QStringLiteral("dialog.js"); }

template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    using Clock = std::chrono::steady_clock;
    for (const auto end = Clock::now() + time; !done();) {
        if (Clock::now() > end) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return true;
}

inline void Wait(std::chrono::milliseconds time) { Within(time, [] { return false; }); }

struct TestWindow {
    explicit TestWindow(Size size, const QString& title = kTitle)
    {
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        process.start(QStringLiteral("gjs"), { folder + QStringLiteral("/window.js"), title,
                                               QString::number(size.width), QString::number(size.height) });
        if (!Within(std::chrono::seconds(10), [&] { return process.canReadLine(); }))
            throw std::runtime_error("the test window does not open");
    }
    ~TestWindow() { Close(); }

    void Tell(const QString& what)
    {
        process.write(what.toUtf8() + '\n');
        process.waitForBytesWritten();
    }
    void Close()
    {
        if (process.state() == QProcess::NotRunning) return;
        Tell(QStringLiteral("close"));
        if (!Within(std::chrono::seconds(5), [&] { return process.state() == QProcess::NotRunning; })) process.kill();
    }

    QProcess process;
};

// Lets the user do something, and gives what the script then says.
inline std::string User(const QString& script, const QStringList& arguments)
{
    QProcess user;
    user.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    user.start(QStringLiteral("gjs"), QStringList{ folder + QLatin1Char('/') + script } + arguments);
    if (!Within(std::chrono::seconds(20), [&] { return user.state() == QProcess::NotRunning; }) || user.exitCode())
        throw std::runtime_error((script + QLatin1Char(' ') + arguments.join(QLatin1Char(' '))).toStdString() + " did not work");
    return user.readAllStandardOutput().trimmed().toStdString();
}

}
