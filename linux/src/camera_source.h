// The installed camera that is shown: chosen by the user, on only while somebody needs it, and gone when it is unplugged.
#pragma once
#include "cameras.h"
#include "pw_stream.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>

namespace deskcam {

// For Qt's main thread, except for Newest(). None of it waits for a camera.
class CameraSource : public QObject {
    Q_OBJECT

public:
    struct Camera {
        uint64_t serial = 0;
        QString name; // The second of two equal names has " (2)".
    };
    struct Times {
        std::chrono::milliseconds patience{ 5000 }; // So long without a picture is a failure.
        // It stays on for a moment, because call apps open a camera more than once when they start. With what it takes
        // to notice, it is off 3 seconds after the last reader.
        std::chrono::milliseconds linger{ 2000 };
        std::chrono::milliseconds again{ 3000 }; // How often to look for a PipeWire that has ended.
    };

    // `size` is that of the finished pictures, for the choice of the format.
    explicit CameraSource(Size size);
    CameraSource(Size size, Times times);
    ~CameraSource() override;

    const QList<Camera>& List() const { return cameras_; }
    // The camera that is the source, also while it is off or fails.
    const std::optional<Camera>& Chosen() const { return chosen_; }
    // What the user is told about it.
    QString Line() const;

    // Takes this camera as the source. `before` is shown until its first picture is there.
    void Choose(uint64_t serial, std::shared_ptr<const Image> before);
    // Another source was chosen.
    void Stop();

    void SetNeeded(bool needed);
    void SetSize(Size size);
    // Tries a camera that failed once more. It also does when the picture is needed again.
    void Retry();

    // The picture to show, or nothing for black. From any thread.
    std::shared_ptr<const Image> Newest() const;

signals:
    void changed();                  // List(), Chosen() or Line() is another.
    void failed(const QString& why); // It gives no picture. It is still the source, and black.
    void unplugged(const QString& why);

private:
    struct Opening;
    void Connect();
    void Listed();
    void Drop();
    void Open(std::shared_ptr<const Image> before);
    void OpenStream();
    void Close(std::shared_ptr<const Image> before = nullptr);
    void First();
    void Watch();
    void Fail();

    const Times times_;
    Size size_;
    std::unique_ptr<CameraList> list_;
    QList<Camera> cameras_;
    std::optional<Camera> chosen_;
    bool needed_ = false, failing_ = false;
    std::vector<CameraMode> modes_; // Of the chosen one, once it has answered.
    CameraMode mode_;
    std::shared_ptr<const Image> last_;
    std::chrono::steady_clock::time_point since_; // The newest picture came. This clock stands still during sleep.
    QTimer watch_, idle_, ended_, reconnect_;
    mutable std::mutex lock_; // Held to change the two below, and to read them on another thread.
    std::unique_ptr<Opening> opening_;
    int openings_ = 0; // How many there were.
    std::shared_ptr<const Image> before_;
};

}
