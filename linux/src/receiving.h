// Receive from my machines, as the user sees it: the switch and the list of allowed machines in the menu, the question
// about a new one, and what is going on.
#pragma once
#include "engine.h"
#include "instance.h"
#include "receiver.h"
#include "sleep.h"

#include <QAction>
#include <QMenu>
#include <QObject>
#include <memory>

class QDialog;

namespace deskcam {

// In a menu, a single & marks the letter after it.
QString MenuText(QString text);
// The tailscale command, or what a test copy asks in its place.
Tailscale TailscaleOf(const Instance& instance);

// For Qt's main thread.
class Receiving : public QObject {
    Q_OBJECT

public:
    // Off, as at every start. The received picture goes to the engine.
    Receiving(const Instance& instance, Engine& engine);
    ~Receiving() override;

    void AddTo(QMenu& menu);
    bool IsOn() const { return receiver_ != nullptr; }
    void SwitchOn();
    void SwitchOff(); // Takes up to a second while a machine is connected.
    QStringList Lines() const; // What is going on, while it is on.
    void Follow(const Engine::State& state); // Whether somebody looks now, and in which size.

signals:
    void switched(bool on);
    void changed();                 // Lines() became others.
    void asks(const QString& name); // A new machine wants to send, and the question is open.
    void ended(const QString& why); // The picture of a machine that was let in.

private:
    void Changed();
    void Ask();
    void TakeBack(); // The question.
    void ListMachines();

    const Instance& instance_;
    Engine& engine_;
    const Machines machines_;
    QAction switch_;
    QList<QMenu*> lists_; // Allowed machines, one in each menu.
    QStringList listed_;
    std::unique_ptr<Receiver> receiver_; // Only while it is on. Never stored.
    std::unique_ptr<SleepWatch> sleep_;  // The same.
    ReceiverStatus status_;              // The last one that was shown.
    std::unique_ptr<QDialog> question_;  // While a machine waits for the answer.
};

}
