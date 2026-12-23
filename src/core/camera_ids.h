// What the app and the camera DLL must agree on.
#pragma once
#include <guiddef.h>

namespace deskcam {

// {0CDB1D43-4E0C-4C7E-9B0F-5D5C1D7E6C11}  The media source COM class.
inline constexpr GUID kSourceClsid = { 0x0cdb1d43, 0x4e0c, 0x4c7e, { 0x9b, 0x0f, 0x5d, 0x5c, 0x1d, 0x7e, 0x6c, 0x11 } };
inline constexpr wchar_t kSourceClsidText[] = L"{0CDB1D43-4E0C-4C7E-9B0F-5D5C1D7E6C11}";

inline constexpr wchar_t kCameraName[] = L"DeskCam";

// Attributes the app sets on the virtual camera; Windows hands them to the DLL.
// {5B0A5E0B-3B0B-4C29-8A57-0D2B1B0C7A01}  String: SID of the user who runs the app.
inline constexpr GUID kAttrUserSid = { 0x5b0a5e0b, 0x3b0b, 0x4c29, { 0x8a, 0x57, 0x0d, 0x2b, 0x1b, 0x0c, 0x7a, 0x01 } };
// {5B0A5E0B-3B0B-4C29-8A57-0D2B1B0C7A02}  UINT64: width << 32 | height.
inline constexpr GUID kAttrFrameSize = { 0x5b0a5e0b, 0x3b0b, 0x4c29, { 0x8a, 0x57, 0x0d, 0x2b, 0x1b, 0x0c, 0x7a, 0x02 } };

inline constexpr unsigned kFramesPerSecond = 30;

}
