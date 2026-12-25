// Holds the camera as the app will, for loopback_tests and to try it by hand. Not part of the app.
//   camera_tool find                       the path of the camera, or what the user is told
//   camera_tool write 1280x720 [still]     a grey picture that gets lighter 30 times a second, or never changes
// `write` says "ready" and the size once the camera is there. It ends with its input, or when it is killed.
#include "composer.h"
#include "frame_clock.h"
#include "loopback.h"

#include <cstdio>
#include <poll.h>
#include <string>
#include <thread>
#include <vector>

using namespace deskcam;

namespace {
bool InputEnded()
{
    pollfd in{ 0, POLLIN, 0 };
    return poll(&in, 1, 0) > 0;
}

int Write(Size size, bool still)
{
    const auto found = FindCamera();
    std::string problem = found.problem;
    const auto camera = found.path.empty() ? nullptr : Loopback::Open(found.path, size, problem);
    if (!camera) {
        std::fprintf(stderr, "%s\n", problem.c_str());
        return 1;
    }
    size = camera->Size();
    std::printf("ready %ux%u\n", size.width, size.height);
    std::fflush(stdout);

    Composer composer(size);
    std::vector<uint8_t> source(size_t(size.width) * size.height * 4);
    FrameClock clock(std::chrono::steady_clock::now());
    for (unsigned n = 0; !InputEnded();) {
        if (!camera->InUse()) {
            camera->Wait(std::chrono::milliseconds(100));
            continue;
        }
        std::fill(source.begin(), source.end(), uint8_t(still ? 200 : 60 + n++ % 60 * 3));
        if (!camera->Write(composer.Compose({ source.data(), size.width * 4, size }))) {
            std::fprintf(stderr, "The camera is gone\n");
            return 1;
        }
        std::this_thread::sleep_until(clock.Next(std::chrono::steady_clock::now()));
    }
    return 0;
}
}

int main(int argc, char** argv)
{
    const std::string what = argc > 1 ? argv[1] : "";
    Size size;
    if (what == "find") {
        const auto found = FindCamera();
        std::printf("%s\n", found.path.empty() ? found.problem.c_str() : found.path.c_str());
        return found.path.empty() ? 1 : 0;
    }
    if (what == "write" && argc > 2 && std::sscanf(argv[2], "%ux%u", &size.width, &size.height) == 2)
        return Write(size, argc > 3 && std::string(argv[3]) == "still");
    std::fprintf(stderr, "camera_tool find | write <width>x<height> [still]\n");
    return 2;
}
