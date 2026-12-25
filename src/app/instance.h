// The names DeskCam is known by. `DeskCam.exe --test-copy` takes other names, so the
// end-to-end test can run beside the DeskCam a person is using, with its own camera and settings.
#pragma once
#include <cstdint>

#include "core/camera_ids.h"

namespace deskcam {

struct Instance {
    const wchar_t* mutex;
    const wchar_t* trayClass;
    const wchar_t* pickerClass;
    const wchar_t* settingsKey; // Under HKEY_CURRENT_USER.
    const wchar_t* cameraName;
    // Only the test copy: a program beside DeskCam.exe that stands in for Tailscale. It then receives on
    // 127.0.0.1, where the test sender is and no other machine can come.
    const wchar_t* tailscaleForTests;
    // What --install and --uninstall add and remove: a class in HKLM and a folder in Program Files. Those of the
    // test copy only show that the setup works. Its camera, as every DeskCam camera, is the class of the normal one.
    const wchar_t* setupClsid;
    const wchar_t* setupFolder;
    uint16_t port = 47653;       // Where it receives: kFeedPort, except for the second test copy.
    uint16_t otherPort = 47653;  // Where it sends to. A test copy sends to the other test copy.
    bool withoutCamera = false;  // Needs no setup and adds no camera to Windows.
};

inline constexpr wchar_t kTestCopyOption[] = L"--test-copy";
// After it: send to and receive from real machines, with the real Tailscale, as the normal DeskCam does.
inline constexpr wchar_t kRealTailscaleOption[] = L"--tailscale";
// After that: use this port on both ends, when the DeskCam that a person is using has the real one.
inline constexpr wchar_t kPortOption[] = L"--port";
// After that too: run on a PC that is not set up. A test reads the memory that the camera would read.
inline constexpr wchar_t kNoCameraOption[] = L"--no-camera";
// After it: a second test copy beside the first, as if it were on another machine.
inline constexpr wchar_t kSecondOption[] = L"--second";

inline constexpr Instance kNormalInstance{ L"Local\\DeskCam-one-instance", L"DeskCamTray", L"DeskCamPicker",
    L"Software\\DeskCam", L"DeskCam", nullptr, kSourceClsidText, L"DeskCam" };
inline constexpr Instance kTestInstance{ L"Local\\DeskCam-test-copy", L"DeskCamTestTray", L"DeskCamTestPicker",
    L"Software\\DeskCam-test-copy", L"DeskCam test copy", L"deskcam_test_sender.exe",
    L"{7E1B9C52-6A0D-4F0B-9C3E-2D8A54F1B0E7}", L"DeskCam test copy", 47653, 47654 };
inline constexpr Instance kSecondTestInstance{ L"Local\\DeskCam-second-test-copy", L"DeskCamSecondTestTray", L"DeskCamSecondTestPicker",
    L"Software\\DeskCam-second-test-copy", L"DeskCam second test copy", kTestInstance.tailscaleForTests,
    kTestInstance.setupClsid, kTestInstance.setupFolder, 47654, 47653 };

inline constexpr Instance kTestInstanceWithTailscale{ kTestInstance.mutex, kTestInstance.trayClass, kTestInstance.pickerClass,
    kTestInstance.settingsKey, kTestInstance.cameraName, nullptr, kTestInstance.setupClsid, kTestInstance.setupFolder,
    47653, 47653 }; // The real port on both ends.

// Set once, at the start of the program.
inline const Instance* g_instance = &kNormalInstance;

}
