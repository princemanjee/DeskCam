// What an installed camera gives, and how it becomes a picture like any other.
#pragma once
#include "core/camera_format.h"
#include "core/geometry.h"

#include <cstddef>
#include <cstdint>

namespace deskcam {

enum class CameraPixels { Yuy2, Nv12, I420, Bgrx, Mjpg };

// One of the formats of a camera, as PipeWire has to be asked for it.
struct CameraMode {
    CameraPixels pixels = CameraPixels::Yuy2;
    CameraFormat format;
    uint32_t pictures = 0, seconds = 0; // The rate as a fraction. 0 seconds: the camera does not say one.
    bool operator==(const CameraMode& o) const
    {
        return pixels == o.pixels && format.size == o.format.size && pictures == o.pictures && seconds == o.seconds;
    }
};

// A picture in the memory of the camera.
struct CameraPicture {
    struct Plane {
        const uint8_t* data = nullptr;
        size_t bytes = 0;
        uint32_t stride = 0; // Bytes from one row to the next. 0: the rows follow each other without a gap.
    };
    CameraPixels pixels = CameraPixels::Yuy2;
    Size size;
    Plane planes[3];    // With the first one alone, the others follow it in the same memory.
    bool bt709 = false; // Else BT.601, as cameras do that say nothing.
    bool full = false;  // Brightness from 0 to 255, else from 16 to 235.
};

// Writes size.width * size.height * 4 bytes to `bgra`. False when the picture is not whole; what is in `bgra` is then
// of no use.
bool ToBgra(const CameraPicture& from, uint8_t* bgra);

}
