// The names DeskCam is known by. `deskcam --test-copy` takes other names, so that a test can run beside the DeskCam
// that a person is using, with its own camera and settings.
#pragma once
#include <cstdint>

namespace deskcam {

struct Instance {
    const char* service;  // On the message bus. Whoever has it is the running copy.
    const char* settings; // The file, in ~/.config/DeskCam/.
    const char* camera;
    // Only the test copies: a program beside `deskcam` that stands in for Tailscale. They then send and receive on
    // 127.0.0.1, where the test sender is and no other machine can come.
    const char* tailscaleForTests = nullptr;
    uint16_t port = 47653;      // Where it receives: kFeedPort, but for the second test copy.
    uint16_t otherPort = 47653; // Where it sends to. A test copy sends to the other one.
};

inline constexpr char kAppId[] = "io.github.princemanjee.deskcam"; // Also the name of the desktop file.
inline constexpr char kBusPath[] = "/io/github/princemanjee/deskcam";

inline constexpr char kTestCopyOption[] = "--test-copy";
inline constexpr char kSecondOption[] = "--second"; // After it: another test copy, as if it were on another machine.
inline constexpr Instance kNormalInstance{ kAppId, "DeskCam", "DeskCam" };
inline constexpr Instance kTestInstance{ "io.github.princemanjee.deskcam.TestCopy", "DeskCam-test-copy", "DeskCam test copy",
                                         "deskcam_test_sender", 47653, 47654 };
inline constexpr Instance kSecondTestInstance{ "io.github.princemanjee.deskcam.SecondTestCopy", "DeskCam-second-test-copy",
                                               "DeskCam second test copy", kTestInstance.tailscaleForTests, 47654, 47653 };

}
