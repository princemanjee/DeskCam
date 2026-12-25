// The desktop's own dialog for sharing a window or monitor: the ScreenCast portal.
#pragma once
#include "pw_stream.h"

#include <QDBusConnection>
#include <QObject>
#include <QString>
#include <QVariantMap>
#include <functional>

namespace deskcam {

// One dialog and what was picked in it. For Qt's main thread, and it never waits there.
class PortalSession : public QObject {
    Q_OBJECT

public:
    struct Pick {
        PwStream::Target target; // The one who is told owns the connection in it.
        bool window = false;     // Else a monitor.
    };

    // Exactly one of the first three is called, once. This must not be deleted inside of any of them.
    struct Answers {
        std::function<void(const Pick&)> picked;
        std::function<void()> cancelled;
        std::function<void(const QString& why)> failed;
        std::function<void()> closed; // After `picked`: the desktop shares it no longer.
    };

    PortalSession(const QDBusConnection& bus, Answers answers);

    // Takes the dialog away, or stops sharing.
    ~PortalSession() override;

    // `window` is the parent of the dialog, as the portal wants it named, or empty.
    void Ask(const QString& window);

private slots:
    void OnResponse(uint code, const QVariantMap& results);
    void OnClosed();

private:
    void Call(const QString& method, QVariantList arguments, QVariantMap options,
              std::function<void(const QVariantMap&)> then);
    void Create(const QVariantMap& offers);
    void Select(const QVariantMap& offers);
    void Start();
    void Open(const QVariantMap& results);
    void Forget();
    void End(const std::function<void()>& tell);
    void Fail(const QString& why);

    QDBusConnection bus_;
    Answers answers_;
    QString parent_, request_, session_;
    std::function<void(const QVariantMap&)> then_; // What comes after the answer to request_.
    bool answered_ = false, over_ = false;
};

}
