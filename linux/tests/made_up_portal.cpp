#include "made_up_portal.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusUnixFileDescriptor>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace deskcam {

struct OneStream {
    uint node = 0;
    QVariantMap about;
};

QDBusArgument& operator<<(QDBusArgument& a, const OneStream& s)
{
    a.beginStructure();
    a << s.node << s.about;
    a.endStructure();
    return a;
}

const QDBusArgument& operator>>(const QDBusArgument& a, OneStream& s)
{
    a.beginStructure();
    a >> s.node >> s.about;
    a.endStructure();
    return a;
}

namespace {
const QString kService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPath = QStringLiteral("/org/freedesktop/portal/desktop");

QString Text(const QDBusMessage& call)
{
    QString text = call.member();
    for (const QVariant& argument : call.arguments()) {
        if (argument.metaType() == QMetaType::fromType<QString>()) text += QStringLiteral(" \"%1\"").arg(argument.toString());
        if (!argument.canConvert<QDBusArgument>()) continue;
        const auto options = qdbus_cast<QVariantMap>(argument);
        for (auto it = options.begin(); it != options.end(); ++it)
            if (!it.key().endsWith(QStringLiteral("handle_token")))
                text += QStringLiteral(" %1=%2").arg(it.key(), it.value().toString());
    }
    return text;
}

int ConnectToPipeWire()
{
    sockaddr_un at{};
    at.sun_family = AF_UNIX;
    const QByteArray path = qgetenv("XDG_RUNTIME_DIR") + "/pipewire-0";
    qstrncpy(at.sun_path, path.constData(), sizeof at.sun_path);
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (connect(fd, reinterpret_cast<const sockaddr*>(&at), sizeof at)) throw std::runtime_error("no PipeWire runs here");
    return fd;
}
}

MadeUpPortal::MadeUpPortal() : bus_(QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("portal")))
{
    qDBusRegisterMetaType<OneStream>();
    qDBusRegisterMetaType<QList<OneStream>>();
    if (!bus_.registerVirtualObject(kPath, this, QDBusConnection::SubPath) || !bus_.registerService(kService))
        throw std::runtime_error("the made-up portal cannot start");
}

MadeUpPortal::~MadeUpPortal()
{
    bus_.unregisterObject(kPath, QDBusConnection::UnregisterTree);
    bus_.unregisterService(kService);
    QDBusConnection::disconnectFromBus(QStringLiteral("portal"));
}

void MadeUpPortal::Respond(const QDBusMessage& call, uint code, const QVariantMap& results)
{
    const auto options = qdbus_cast<QVariantMap>(call.arguments().constLast());
    const QString me = call.service().mid(1).replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString path = kPath + QStringLiteral("/request/%1/%2").arg(me, options.value(QStringLiteral("handle_token")).toString());
    bus_.send(call.createReply(QVariant::fromValue(QDBusObjectPath(path))));
    if (call.member() == QStringLiteral("Start") && user == User::NeverAnswers) return;
    auto response = QDBusMessage::createSignal(path, QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"));
    response << code << results;
    bus_.send(response);
}

bool MadeUpPortal::handleMessage(const QDBusMessage& call, const QDBusConnection&)
{
    const QString what = call.member();
    if (what == QStringLiteral("GetAll")) {
        const QVariantMap offers{ { QStringLiteral("AvailableSourceTypes"), kinds },
                                  { QStringLiteral("AvailableCursorModes"), pointers } };
        return bus_.send(screenCast ? call.createReply(offers)
                                    : call.createErrorReply(QDBusError::UnknownInterface, QStringLiteral("no such interface")));
    }
    // PipeWire's own library asks for the rights of its threads here.
    if (what == QStringLiteral("Get")) return false;
    if (what == QStringLiteral("Close")) {
        calls << (call.path().contains(QStringLiteral("/session/")) ? QStringLiteral("Close session") : QStringLiteral("Close dialog"));
        return bus_.send(call.createReply());
    }
    calls << Text(call);
    if (what == QStringLiteral("Register"))
        return bus_.send(registry ? call.createReply()
                                  : call.createErrorReply(QDBusError::UnknownInterface, QStringLiteral("no such interface")));
    if (what == QStringLiteral("CreateSession")) {
        static int count = 0;
        session_ = kPath + QStringLiteral("/session/made_up/%1").arg(++count);
        Respond(call, 0, { { QStringLiteral("session_handle"), session_ } });
        return true;
    }
    if (what == QStringLiteral("SelectSources")) {
        Respond(call, 0, {});
        return true;
    }
    if (what == QStringLiteral("Start")) {
        QVariantMap about{ { QStringLiteral("source_type"), kind } };
        if (serial) about.insert(QStringLiteral("pipewire-serial"), qulonglong(*serial));
        const QVariant streams = QVariant::fromValue(QList<OneStream>{ { node, about } });
        if (user == User::Cancels) Respond(call, 1, {});
        else if (user == User::IsTurnedAway) Respond(call, 2, {});
        else Respond(call, 0, { { QStringLiteral("streams"), streams } });
        return true;
    }
    if (what == QStringLiteral("OpenPipeWireRemote")) {
        const int fd = ConnectToPipeWire();
        bus_.send(call.createReply(QVariant::fromValue(QDBusUnixFileDescriptor(fd)))); // Which makes its own copy.
        close(fd);
        return true;
    }
    return false;
}

void MadeUpPortal::StopSharing()
{
    bus_.send(QDBusMessage::createSignal(session_, QStringLiteral("org.freedesktop.portal.Session"), QStringLiteral("Closed")));
}

}
