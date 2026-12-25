// The window or monitor that is shown on a Wayland desktop, picked in the desktop's own dialog.
#pragma once
#include "portal.h"
#include "pw_stream.h"

#include <QDBusConnection>
#include <QObject>
#include <QString>
#include <memory>
#include <mutex>

namespace deskcam {

// For Qt's main thread, except for Newest().
class ScreenSource : public QObject {
    Q_OBJECT

public:
    explicit ScreenSource(const QDBusConnection& bus = QDBusConnection::sessionBus());

    // Stops sharing, and takes an open dialog away.
    ~ScreenSource() override;

    // Opens the dialog, unless it is open. What is shown now goes on until another source has its first picture.
    // `window` is the parent of the dialog, as the portal wants it named, or empty.
    void Choose(const QString& window = {});

    // Another source was chosen: nothing is shown and shared any more. A dialog that is open stays.
    void Stop();

    // While nobody needs the picture, the desktop makes none. It then keeps the source, so no dialog comes again.
    void SetNeeded(bool needed);

    // The picture to show, or nothing for black. From any thread.
    std::shared_ptr<const Image> Newest() const;

    // What is shown now. The desktop does not say which window or monitor it is.
    enum class Kind { Nothing, Window, Monitor };
    Kind Now() const;

signals:
    void shown();                    // Another source is there, with its first picture.
    void cancelled();                // The user picked nothing. What was shown goes on.
    void failed(const QString& why); // The dialog or the new source does not work. What was shown goes on.
    void ended(const QString& why);  // Nothing is shown now. `why` also asks for another source.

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
