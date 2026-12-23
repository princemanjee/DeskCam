#include "app/virtual_camera.h"

#include "core/camera_ids.h"

#include <sddl.h>

#include <vector>

using winrt::check_bool;
using winrt::check_hresult;

namespace deskcam {

VirtualCamera::VirtualCamera(const std::wstring& userSid, Size size)
{
    check_hresult(MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_Session,
        MFVirtualCameraAccess_CurrentUser, kCameraName, kSourceClsidText, nullptr, 0, camera_.put()));
    check_hresult(camera_->SetString(kAttrUserSid, userSid.c_str()));
    check_hresult(camera_->SetUINT64(kAttrFrameSize, uint64_t(size.width) << 32 | size.height));
    const HRESULT started = camera_->Start(nullptr);
    if (FAILED(started)) {
        camera_->Remove();
        camera_->Shutdown();
        winrt::throw_hresult(started);
    }
}

VirtualCamera::~VirtualCamera()
{
    camera_->Remove();
    camera_->Shutdown();
}

std::wstring CurrentUserSid()
{
    winrt::handle token;
    check_bool(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, token.put()));
    DWORD size = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    std::vector<BYTE> data(size);
    check_bool(GetTokenInformation(token.get(), TokenUser, data.data(), size, &size));
    wchar_t* text = nullptr;
    check_bool(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid, &text));
    std::wstring sid = text;
    LocalFree(text);
    return sid;
}

}
