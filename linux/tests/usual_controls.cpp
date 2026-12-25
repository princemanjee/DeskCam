// Loaded into the desktop's PipeWire by `bun run linux:e2e`, for webcam.h: cameras then have the usual controls, such as
// the one for brightness, and no others. The kernel's test driver also has some that are a list of numbers, which no
// webcam was seen to have. PipeWire 1.6.2 reads such a one as a single number, fails, and then WirePlumber 0.5.13 never
// connects anybody to the camera.
#include <cerrno>
#include <cstdarg>
#include <dlfcn.h>
#include <linux/videodev2.h>

extern "C" int ioctl(int fd, unsigned long request, ...) noexcept
{
    va_list rest;
    va_start(rest, request);
    void* const with = va_arg(rest, void*);
    va_end(rest);
    static const auto real = reinterpret_cast<int (*)(int, unsigned long, void*)>(dlsym(RTLD_NEXT, "ioctl"));
    const int result = real(fd, request, with);
    const auto what = static_cast<__u32>(request); // PipeWire has it in an int, so the upper half can be all ones.
    // Both begin with the number of the control. The usual ones come first.
    if (result || (what != VIDIOC_QUERYCTRL && what != VIDIOC_QUERY_EXT_CTRL) || *static_cast<__u32*>(with) < V4L2_CID_LASTP1)
        return result;
    errno = EINVAL; // As after the last one.
    return -1;
}
