// The names DeskCam is known by. `DeskCam.exe --test-copy` takes other names, so the
// end-to-end test can run beside the DeskCam a person is using, with its own camera and settings.
#pragma once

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
};

inline constexpr wchar_t kTestCopyOption[] = L"--test-copy";

inline constexpr Instance kNormalInstance{ L"Local\\DeskCam-one-instance", L"DeskCamTray", L"DeskCamPicker",
    L"Software\\DeskCam", L"DeskCam", nullptr };
inline constexpr Instance kTestInstance{ L"Local\\DeskCam-test-copy", L"DeskCamTestTray", L"DeskCamTestPicker",
    L"Software\\DeskCam-test-copy", L"DeskCam test copy", L"deskcam_test_sender.exe" };

// Set once, at the start of the program.
inline const Instance* g_instance = &kNormalInstance;

}
