// Tells when the computer goes to sleep, in time to say goodbye, and when it wakes.
#pragma once
#include <QDBusUnixFileDescriptor>
#include <QObject>

namespace deskcam {

// While this exists, the system waits with sleeping until `sleeps` was handled, for some seconds at most. For Qt's main
// thread. Where nobody tells, as in a container, nothing happens.
class SleepWatch : public QObject {
    Q_OBJECT

public:
    SleepWatch();

signals:
    void sleeps(); // The computer waits until this returns.
    void woke();

private slots:
    void PrepareForSleep(bool before);

private:
    void Hold();

    bool asleep_ = false;
    QDBusUnixFileDescriptor hold_; // The system waits while it is open.
};

}
