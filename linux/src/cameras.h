// The cameras that are installed on this computer, as PipeWire knows them.
#pragma once
#include "camera_picture.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace deskcam {

// For any thread but PipeWire's, on which the functions that it is given are called.
class CameraList {
public:
    struct Camera {
        uint64_t serial = 0; // Never given out again, unlike the number of the node.
        uint32_t node = 0;
        std::string name;
        bool operator==(const Camera&) const = default;
    };

    // `changed` is called when Now() or Over() is another. `ours` tells whether a device is a camera of DeskCam itself.
    // Empty when no PipeWire runs.
    static std::unique_ptr<CameraList> Open(std::function<void()> changed, std::function<bool(const std::string& path)> ours);

    // Nothing is called after this.
    ~CameraList();
    CameraList(const CameraList&) = delete;
    CameraList& operator=(const CameraList&) = delete;

    // In the order in which they came, without DeskCam's own. Switches no camera on.
    std::vector<Camera> Now() const;

    // PipeWire has ended, and with it the list.
    bool Over() const;

    // Asks for the formats of the camera that DeskCam can show. No answer comes when the camera is gone.
    void AskModes(uint64_t serial, std::function<void(std::vector<CameraMode>)> answer);

    // Whether DeskCam uses the camera. When it no longer does, the camera is switched off as soon as no other program
    // uses it either. The desktop would leave it on for 5 seconds more.
    void SetUsed(uint64_t serial, bool used);

private:
    struct Impl;
    explicit CameraList(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}
