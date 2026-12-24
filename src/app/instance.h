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
};

inline constexpr wchar_t kTestCopyOption[] = L"--test-copy";

inline constexpr Instance kNormalInstance{ L"Local\\DeskCam-one-instance", L"DeskCamTray", L"DeskCamPicker",
    L"Software\\DeskCam", L"DeskCam" };
inline constexpr Instance kTestInstance{ L"Local\\DeskCam-test-copy", L"DeskCamTestTray", L"DeskCamTestPicker",
    L"Software\\DeskCam-test-copy", L"DeskCam test copy" };

// Set once, at the start of the program.
inline const Instance* g_instance = &kNormalInstance;

}
