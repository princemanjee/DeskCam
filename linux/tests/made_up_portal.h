// The ScreenCast portal without a desktop: it answers as it is told, and remembers what it was asked. Needs a
// message bus and a running PipeWire (linux/tests/session.sh).
#pragma once
#include <QDBusConnection>
#include <QDBusVirtualObject>
#include <QStringList>
#include <QVariantMap>
#include <optional>

namespace deskcam {

class MadeUpPortal : public QDBusVirtualObject {
public:
    enum class User { Shares, Cancels, NeverAnswers, IsTurnedAway };

    MadeUpPortal();
    ~MadeUpPortal() override; // As when the portal crashes.

    // What the next dialog gives.
    User user = User::Shares;
    uint32_t node = 0;
    std::optional<uint64_t> serial;
    uint kind = 2;
    // What this desktop can do.
    uint kinds = 7, pointers = 7;
    bool screenCast = true, registry = true;

    // Every call, as "Method key=value ...", and "Close" with what is closed.
    QStringList calls;
    int Count(const QString& call) const { return int(calls.count(call)); }

    // The desktop's "stop sharing", for the newest session.
    void StopSharing();

    bool handleMessage(const QDBusMessage& message, const QDBusConnection& connection) override;
    QString introspect(const QString&) const override { return {}; }

private:
    void Respond(const QDBusMessage& call, uint code, const QVariantMap& results);

    QDBusConnection bus_;
    QString session_;
};

}
