// The window or monitor that is shown on an X11 desktop, picked in our own list, because no such desktop has a dialog.
#pragma once
#include "screen.h"
#include "x11_capture.h"

#include <QPointer>
#include <mutex>

namespace deskcam {

class X11Picker;

// Whether this is an X11 desktop. On a Wayland one, a program can also run on X11, but sees only others that do.
bool OnX11();

class X11Screen : public Screen {
    Q_OBJECT

public:
    X11Screen();
    ~X11Screen() override;

    void Choose() override;
    void Stop() override;
    void SetNeeded(bool needed) override;
    void SetHideTitleBar(bool hide) override;
    std::shared_ptr<const Image> Newest() const override;
    Kind Now() const override;

private:
    void Use(const X11Target& target, std::unique_ptr<X11Capture> capture);
    void Ended(const X11Capture* capture);
    void Replace(std::unique_ptr<X11Capture> capture);

    bool needed_ = false, hide_ = true;
    X11Target target_;
    QPointer<X11Picker> picker_;
    mutable std::mutex lock_; // Held to change now_, and to read it on another thread.
    std::unique_ptr<X11Capture> now_;
};

}
