// The window or monitor that is shown on a Wayland desktop, picked in the desktop's own dialog.
#pragma once
#include "portal.h"
#include "pw_stream.h"
#include "screen.h"

#include <QDBusConnection>
#include <QObject>
#include <QString>
#include <memory>
#include <mutex>

namespace deskcam {

// For Qt's main thread, except for Newest().
class ScreenSource : public Screen {
    Q_OBJECT

public:
    explicit ScreenSource(const QDBusConnection& bus = QDBusConnection::sessionBus());

    // Stops sharing, and takes an open dialog away.
    ~ScreenSource() override;

    // Opens the dialog, unless it is open. What is shown now goes on until another source has its first picture.
    // `window` is the parent of the dialog, as the portal wants it named, or empty.
    void Choose(const QString& window);
    void Choose() override { Choose(QString()); }

    // Another source was chosen: nothing is shown and shared any more. A dialog that is open stays.
    void Stop() override;

    // While nobody needs the picture, the desktop makes none. It then keeps the source, so no dialog comes again.
    void SetNeeded(bool needed) override;

    std::shared_ptr<const Image> Newest() const override;

    // The desktop does not say which window or monitor it is.
    Kind Now() const override;

private:
    struct Source;
    std::unique_ptr<Source> MakeSource(const QString& window);
    void Picked(const PortalSession::Pick& pick);
    void First(const Source* source);
    void Ended(const Source* source);
    void Drop(std::unique_ptr<Source>& source);

    const QDBusConnection bus_;
    bool needed_ = false;
    std::unique_ptr<Source> asked_, next_; // One whose dialog is open, and one without a picture yet.
    mutable std::mutex lock_;              // Held to change now_, and to read it on another thread.
    std::unique_ptr<Source> now_;
};

}
