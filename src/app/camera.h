// A camera of this PC, open only while its picture is used. The preview, the running picture and the sender share
// one Camera, so that the device is never opened twice.
#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>

#include "core/geometry.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace deskcam {

// BGRA, the top row first, without gaps.
struct CameraPicture {
    Size size;
    std::vector<uint8_t> bgra;
};

// The open device. It closes when this is destroyed. Used on one thread.
class OpenedCamera {
public:
    virtual ~OpenedCamera() = default;
    // Whether its format is still the best one for this frame size.
    virtual bool Suits(Size frame) const = 0;
    // Waits for the next picture. False when none came in this time. Throws when the device fails.
    virtual bool Read(CameraPicture& into, DWORD ms) = 0;
};

struct CameraRules {
    std::function<std::unique_ptr<OpenedCamera>(const std::wstring& link, Size frame)> open; // Throws when it cannot.
    std::function<bool(const std::wstring& link)> isThere; // Whether Windows still lists it.
    std::function<void()> changed; // It has another state, or is gone. Called on a thread of its own.
    DWORD silentMs = 5000; // Without a picture for this long, it has failed.
    DWORD openMs = 10000;  // And without being open for this long. Windows holds a camera back until 5 s after it was plugged in.
    DWORD retryMs = 2000;
    DWORD lingerMs = 500;  // It stays open for this long, so that the preview can hand it to the running picture.
    DWORD settleMs = 300;  // After a failure, for Windows to notice that the camera was unplugged.
};

// How the list names cameras. The second of two equal names gets " (2)".
std::vector<std::wstring> CameraLabels(const std::vector<std::wstring>& names);

class CameraUser;

class Camera : public std::enable_shared_from_this<Camera> {
public:
    enum class State { Off, Starting, Live, NoPicture, Refused };

    Camera(std::wstring link, std::wstring name, CameraRules rules)
        : link_(std::move(link)), name_(std::move(name)), rules_(std::move(rules)) {}

    const std::wstring& Link() const { return link_; }
    const std::wstring& Name() const { return name_; }

    State Now() const;
    std::wstring Problem() const; // Why there is no picture, for the owner. Empty when nothing is wrong.

    // Unplugged. This is final: when it is plugged in again, it is another Camera.
    bool Gone() const { return gone_; }
    void TakenAway();

    bool Running() const; // Whether the device is open, or is being opened or closed.
    void Hurry();         // DeskCam ends: close as soon as nobody uses it.

private:
    friend CameraUser;
    void SetUse(const CameraUser* use, Size frame);
    void EndUse(const CameraUser* use);
    void NoticeSilence();

    void Run();
    void Show();
    void Fail(HRESULT why);
    bool Finished();
    bool Needed() const; // With the lock held.
    Size Frame() const;  // With the lock held.
    void SetState(State state);

    const std::wstring link_, name_;
    const CameraRules rules_;
    std::atomic<bool> gone_ = false;

    mutable std::mutex lock_;
    std::condition_variable wake_;
    std::map<const CameraUser*, Size> uses_;
    Size frame_;             // The last one that was asked for.
    uint64_t lastUsedAt_ = 0;
    bool opening_ = false;
    uint64_t pictureAt_ = 0; // When the last picture came, or when opening began or ended.
    bool running_ = false;   // Its thread is there: only while it is needed.
    bool hurry_ = false;
    State state_ = State::Off;
    std::shared_ptr<CameraPicture> picture_; // Empty: show black.
    uint64_t version_ = 0;                   // Raised with every change of picture_.
};

// The camera is on while there is one of these.
class CameraUser {
public:
    CameraUser(std::shared_ptr<Camera> camera, Size frame) : camera_(std::move(camera)) { camera_->SetUse(this, frame); }
    ~CameraUser() { camera_->EndUse(this); }
    CameraUser(const CameraUser&) = delete;

    void For(Size frame) { camera_->SetUse(this, frame); }

    // False when nothing has changed since the last call. The picture is empty when black is to be shown.
    bool Next(std::shared_ptr<const CameraPicture>& picture);

private:
    const std::shared_ptr<Camera> camera_;
    uint64_t seen_ = 0;
};

}
