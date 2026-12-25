// The one-time machine setup: the camera DLL in Program Files, registered in HKLM.
#pragma once
#include <windows.h>

namespace deskcam {

// True when the DLL next to this program is the one that is registered.
bool IsInstalled();

// These need administrator rights. They add and remove what g_instance names.
HRESULT Install();
HRESULT Uninstall();

// Runs this program again as administrator with the given option and returns its exit code.
HRESULT RunElevated(const wchar_t* option);

bool IsElevated();

}
