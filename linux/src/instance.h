// The names DeskCam is known by. `deskcam --test-copy` takes other names, so that a test can run beside the DeskCam
// that a person is using, with its own camera and settings.
#pragma once

namespace deskcam {

struct Instance {
    const char* service;  // On the message bus. Whoever has it is the running copy.
    const char* settings; // The file, in ~/.config/DeskCam/.
    const char* camera;
    // Only the test copy: a program beside `deskcam` that stands in for Tailscale. It then receives on 127.0.0.1, where
    // the test sender is and no other machine can come.
    const char* tailscaleForTests = nullptr;
};

inline constexpr char kAppId[] = "io.github.princemanjee.deskcam"; // Also the name of the desktop file.
inline constexpr char kBusPath[] = "/io/github/princemanjee/deskcam";

inline constexpr char kTestCopyOption[] = "--test-copy";
inline constexpr Instance kNormalInstance{ kAppId, "DeskCam", "DeskCam" };
inline constexpr Instance kTestInstance{ "io.github.princemanjee.deskcam.TestCopy", "DeskCam-test-copy", "DeskCam test copy",
                                         "deskcam_test_sender" };

}
