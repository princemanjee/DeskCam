#include "sleep.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

namespace deskcam {

namespace {
const QString kService = QStringLiteral("org.freedesktop.login1"), kPath = QStringLiteral("/org/freedesktop/login1"),
              kManager = QStringLiteral("org.freedesktop.login1.Manager");
}

SleepWatch::SleepWatch()
{
    QDBusConnection::systemBus().connect(kService, kPath, kManager, QStringLiteral("PrepareForSleep"), this, SLOT(PrepareForSleep(bool)));
    Hold();
}

void SleepWatch::Hold()
{
    auto ask = QDBusMessage::createMethodCall(kService, kPath, kManager, QStringLiteral("Inhibit"));
    ask << QStringLiteral("sleep") << QStringLiteral("DeskCam") << QStringLiteral("Tells the other computer that the picture ends")
        << QStringLiteral("delay");
    auto* const answer = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(ask), this);
    connect(answer, &QDBusPendingCallWatcher::finished, this, [this, answer] {
        const QDBusPendingReply<QDBusUnixFileDescriptor> reply = *answer;
        if (reply.isValid() && !asleep_) hold_ = reply.value();
        answer->deleteLater();
    });
}

void SleepWatch::PrepareForSleep(bool before)
{
    asleep_ = before;
    if (before) {
        emit sleeps();
        hold_ = {};
    } else {
        Hold();
        emit woke();
    }
}

}
