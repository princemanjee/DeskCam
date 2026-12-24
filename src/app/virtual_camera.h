#pragma once
#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfvirtualcamera.h>

#include "core/geometry.h"

#include <string>

namespace deskcam {

// The DeskCam device in Windows. It exists as long as this object, and Windows
// removes it by itself if the process dies.
class VirtualCamera {
public:
    VirtualCamera(const std::wstring& userSid, Size size);
    ~VirtualCamera();
    VirtualCamera(const VirtualCamera&) = delete;

private:
    winrt::com_ptr<IMFVirtualCamera> camera_;
};

std::wstring CurrentUserSid();

// The SID of this sign-in, which only its own programs hold. The test copy uses it, so its
// frames go through other shared memory than those of the DeskCam in use.
std::wstring LogonSid();

}
