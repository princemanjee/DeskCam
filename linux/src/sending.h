// Send to, as the user sees it: the owner's computers in the menu, "Stop sending", and what is going on.
#pragma once
#include "instance.h"
#include "pw_stream.h" // For Image.
#include "sender.h"
#include "sleep.h"

#include <QAction>
#include <QMenu>
#include <QObject>
#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <mutex>

namespace deskcam {

// The picture of this computer's own source, as another machine gets it: black while the source is off, and after a
// pause until it has a new one. The one of before the pause is never given.
class OwnPicture {
public:
    using Source = std::function<std::shared_ptr<const Image>()>; // The newest one, from any thread.
    explicit OwnPicture(Source source) : source_(std::move(source)) {}

    // Whether the source makes pictures. To be called before it begins to.
    void SetOn(bool on);
    // From any thread. Nothing for black.
    std::shared_ptr<const Image> Now() const;

private:
    const Source source_;
    mutable std::mutex lock_;
    bool on_ = false;
    std::shared_ptr<const Image> old_; // The last one of before the pause.
};

// For Qt's main thread.
class Sending : public QObject {
    Q_OBJECT

public:
    // Off, as at every start. Nothing but `source` is ever sent, so never a picture that was received.
    Sending(const Instance& instance, OwnPicture::Source source);
    ~Sending() override;

    void AddTo(QMenu& menu);
    bool IsOn() const { return sender_ != nullptr; }
    void SwitchOn(const Peer& to);
    void SwitchOff(); // Takes up to a second while a machine is connected.
    // What is going on, or why it stopped by itself, until the next time. Empty when there is nothing to say.
    QString Line() const;
    // The other machine uses the picture, in this size.
    std::optional<Size> Wanted() const { return status_.wanted; }
    // Whether the source makes pictures. To be called before it begins to.
    void SetSourceOn(bool on) { picture_.SetOn(on); }

signals:
    void changed();                   // IsOn(), Line() or Wanted() is another.
    void stopped(const QString& why); // By itself.

private:
    void Changed();
    void Look(); // For the owner's computers.
    void List(const Peers& found);

    const Instance& instance_;
    OwnPicture picture_;
    QAction stop_;
    QList<QMenu*> lists_; // Send to, one in each menu.
    QStringList listed_;
    std::atomic<bool> over_ = false;
    std::future<void> look_; // While Tailscale is asked.
    bool looking_ = false;
    std::unique_ptr<FeedSender> sender_; // Only while it is on. Never stored.
    std::unique_ptr<SleepWatch> sleep_;  // The same.
    SenderStatus status_;                // The last one that was shown.
};

}
