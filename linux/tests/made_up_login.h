// The part of the system that sends the computer to sleep, as far as DeskCam asks it. The test says when.
#pragma once
#include "../../tests/check.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#include <QDBusVirtualObject>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace deskcam {

class MadeUpLogin : public QDBusVirtualObject {
public:
    MadeUpLogin() : bus_(QDBusConnection::connectToBus(QDBusConnection::SystemBus, QStringLiteral("login")))
    {
        CHECK(bus_.registerVirtualObject(QStringLiteral("/org/freedesktop/login1"), this));
        CHECK(bus_.registerService(QStringLiteral("org.freedesktop.login1")));
    }
    ~MadeUpLogin() override
    {
        bus_.unregisterService(QStringLiteral("org.freedesktop.login1"));
        QDBusConnection::disconnectFromBus(QStringLiteral("login"));
        if (end_ >= 0) close(end_);
    }

    int asked = 0;
    QString words; // What for, by whom, and how.

    // Whether DeskCam holds up the sleep now: its end of the pipe is open.
    bool Holds() const
    {
        pollfd p{ end_, 0, 0 };
        return end_ >= 0 && poll(&p, 1, 0) >= 0 && !(p.revents & (POLLERR | POLLHUP));
    }
    void Sleep(bool before)
    {
        auto signal = QDBusMessage::createSignal(QStringLiteral("/org/freedesktop/login1"), QStringLiteral("org.freedesktop.login1.Manager"),
                                                 QStringLiteral("PrepareForSleep"));
        signal << before;
        CHECK(bus_.send(signal));
    }

    bool handleMessage(const QDBusMessage& call, const QDBusConnection&) override
    {
        if (call.member() != QStringLiteral("Inhibit")) return false;
        const auto a = call.arguments();
        ++asked;
        words = a.value(0).toString() + QLatin1Char(' ') + a.value(1).toString() + QLatin1Char(' ') + a.value(3).toString();
        int ends[2];
        CHECK(!pipe2(ends, O_CLOEXEC));
        if (end_ >= 0) close(end_);
        end_ = ends[0];
        const QDBusUnixFileDescriptor hers(ends[1]); // A copy.
        close(ends[1]);
        return bus_.send(call.createReply(QVariant::fromValue(hers)));
    }
    QString introspect(const QString&) const override { return {}; }

private:
    QDBusConnection bus_;
    int end_ = -1;
};

}
