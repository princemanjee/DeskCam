// The windows and monitors of an X11 desktop, and the pictures of one of them. Not for Wayland.
#pragma once
#include "pw_stream.h" // For Image.

#include <QObject>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace deskcam {

struct X11Target {
    bool window = false; // Else a monitor.
    uint32_t id = 0;     // The window, or the name of the monitor as an atom.
    std::string label;   // For the user, in UTF-8.
    bool SameAs(const X11Target& other) const { return window == other.window && id == other.id; }
};

// Monitors first, then the windows that a person would name, without our own. Empty when there is no X server.
std::vector<X11Target> ListX11Targets();

// What to tell the user when it is gone. It also asks for another source.
std::string X11Gone(bool window);

// Has a connection to the X server and a thread of its own, so a slow server never holds up anybody else.
class X11Capture : public QObject {
    Q_OBJECT

public:
    // Empty when it fails, and `problem` says why.
    static std::unique_ptr<X11Capture> Open(const X11Target& target, bool hideTitleBar, std::string& problem);
    ~X11Capture() override;

    bool IsWindow() const;

    // On at the start. While it is off, no picture is made, and the last one stays. The first one after that is another
    // image, also when it looks the same.
    void SetActive(bool active);

    // A window without the bar and frame that the window manager drew around it, or with them. A bar that the app draws
    // itself always stays.
    void SetHideTitleBar(bool hide);

    // The newest picture, with the pointer in it. Nothing before the first one and after the end. A minimised window
    // keeps its last one. From any thread.
    std::shared_ptr<const Image> Newest() const;

    // The window was closed or the monitor is gone, and no picture comes any more.
    bool Ended() const;

signals:
    void ended(); // From the thread. Once.

private:
    struct Impl;
    X11Capture();
    std::unique_ptr<Impl> impl_;
};

}
