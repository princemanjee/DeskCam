#include "camera_picture.h"

#include <libyuv/convert.h>
#include <libyuv/convert_argb.h>
#include <libyuv/planar_functions.h>
#include <memory>

namespace deskcam {

namespace {
using Plane = CameraPicture::Plane;

// Gives the plane its stride, if it has all of its rows.
bool Whole(Plane& plane, size_t row, size_t rows)
{
    if (!plane.stride) plane.stride = uint32_t(row);
    return plane.data && plane.stride >= row && plane.bytes >= plane.stride * (rows - 1) + row;
}

// The plane that follows `before` in the same memory, unless the camera gave it on its own.
void Follow(Plane& plane, const Plane& before, size_t rows, uint32_t stride)
{
    if (plane.data) return;
    const size_t start = size_t(before.stride) * rows;
    if (before.bytes > start) plane = { before.data + start, before.bytes - start, stride };
}
}

bool ToBgra(const CameraPicture& from, uint8_t* bgra)
{
    const int width = int(from.size.width), height = int(from.size.height), out = width * 4;
    if (width <= 0 || height <= 0) return false;
    const size_t row = size_t(width), rows = size_t(height), half = (row + 1) / 2, halfRows = (rows + 1) / 2;
    const auto& colours = from.bt709 ? (from.full ? libyuv::kYuvF709Constants : libyuv::kYuvH709Constants)
                                     : (from.full ? libyuv::kYuvJPEGConstants : libyuv::kYuvI601Constants);
    Plane a = from.planes[0], b = from.planes[1], c = from.planes[2];
    switch (from.pixels) {
    case CameraPixels::Yuy2:
        return Whole(a, half * 4, rows)
            && !libyuv::YUY2ToARGBMatrix(a.data, int(a.stride), bgra, out, &colours, width, height);
    case CameraPixels::Bgrx:
        return Whole(a, row * 4, rows) && !libyuv::ARGBCopy(a.data, int(a.stride), bgra, out, width, height);
    case CameraPixels::Nv12:
        if (!Whole(a, row, rows)) return false;
        Follow(b, a, rows, a.stride + a.stride % 2);
        return Whole(b, half * 2, halfRows)
            && !libyuv::NV12ToARGBMatrix(a.data, int(a.stride), b.data, int(b.stride), bgra, out, &colours, width, height);
    case CameraPixels::I420:
        if (!Whole(a, row, rows)) return false;
        Follow(b, a, rows, (a.stride + 1) / 2);
        if (!Whole(b, half, halfRows)) return false;
        Follow(c, b, halfRows, b.stride);
        return Whole(c, half, halfRows)
            && !libyuv::I420ToARGBMatrix(a.data, int(a.stride), b.data, int(b.stride), c.data, int(c.stride), bgra, out,
                                         &colours, width, height);
    case CameraPixels::Mjpg: {
        int w = 0, h = 0; // What the picture itself says.
        if (!a.data || libyuv::MJPGSize(a.data, a.bytes, &w, &h) || w != width || h != height) return false;
        // Not MJPGToARGB: it takes the brightness for one from 16 to 235, and here it goes from 0 to 255.
        const size_t small = half * halfRows;
        const auto planes = std::make_unique_for_overwrite<uint8_t[]>(row * rows + small * 2);
        uint8_t *const y = planes.get(), *const u = y + row * rows, *const v = u + small;
        const int side = int(half);
        return !libyuv::MJPGToI420(a.data, a.bytes, y, width, u, side, v, side, width, height, width, height)
            && !libyuv::I420ToARGBMatrix(y, width, u, side, v, side, bgra, out, &libyuv::kYuvJPEGConstants, width, height);
    }
    }
    return false;
}

}
