// The window or monitor that is shown. How it is picked and captured depends on the desktop: screen_source.h for
// Wayland, x11_screen.h for X11.
#pragma once
#include "pw_stream.h" // For Image.

#include <QObject>
#include <QString>
#include <memory>

namespace deskcam {

// For Qt's main thread, except for Newest().
class Screen : public QObject {
    Q_OBJECT

public:
    enum class Kind { Nothing, Window, Monitor };

    // Lets the user pick, unless that goes on already. What is shown now stays until something is picked.
    virtual void Choose() = 0;

    // Another source was chosen: nothing is shown and shared any more. A list or dialog that is open stays.
    virtual void Stop() = 0;

    // While nobody needs the picture, none is made. The source stays.
    virtual void SetNeeded(bool needed) = 0;

    // Without the title bar of a window, where the desktop says where that is.
    virtual void SetHideTitleBar(bool) {}

    // The picture to show, or nothing for black. From any thread.
    virtual std::shared_ptr<const Image> Newest() const = 0;

    virtual Kind Now() const = 0;

signals:
    void shown();                    // Another source is there.
    void cancelled();                // The user picked nothing. What was shown goes on.
    void failed(const QString& why); // The dialog or the new source does not work. What was shown goes on.
    void ended(const QString& why);  // Nothing is shown now. `why` also asks for another source.
};

}
