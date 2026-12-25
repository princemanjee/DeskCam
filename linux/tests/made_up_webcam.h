// An installed camera that does not exist: a PipeWire node with the formats of a camera, which gives a grey picture 30
// times a second while somebody takes them. Needs a running PipeWire (linux/tests/session.sh).
#pragma once
#include "camera_picture.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace deskcam {

class MadeUpWebcam {
public:
    struct About {
        std::string name = "Made-up camera";
        std::vector<CameraMode> modes = { Mode(CameraPixels::Yuy2, { 1280, 720 }) };
        std::string path = {}; // Of the device that it says it is.
    };
    static CameraMode Mode(CameraPixels pixels, Size size, uint32_t rate = 30)
    {
        return { pixels, { size, double(rate), pixels == CameraPixels::Mjpg }, rate, 1 };
    }

    explicit MadeUpWebcam(const About& about);
    MadeUpWebcam() : MadeUpWebcam(About{}) {}
    ~MadeUpWebcam(); // As when it is unplugged.
    MadeUpWebcam(const MadeUpWebcam&) = delete;

    // The brightness, from 16 to 235.
    void SetGrey(uint8_t grey);
    // It is on, but gives nothing.
    void SetSilent(bool silent);
    // As when the device fails.
    void Break();

    // Whether somebody takes its pictures now.
    bool On() const;
    // The format that was asked for last.
    CameraMode Now() const;
    int Starts() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A grey picture of a camera, all planes one after the other.
std::vector<uint8_t> GreyPicture(CameraPixels pixels, Size size, uint8_t grey);

}
