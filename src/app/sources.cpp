#include "app/sources.h"

#include "app/cameras.h"

#include <dwmapi.h>

#include <algorithm>

namespace deskcam {

namespace {
BOOL CALLBACK AddMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM param)
{
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    std::wstring number = info.szDevice; // \\.\DISPLAY3
    number.erase(0, number.find_first_of(L"0123456789"));
    const auto& r = info.rcMonitor;
    std::wstring label = L"Monitor " + number + L"  (" + std::to_wstring(r.right - r.left) + L" x "
        + std::to_wstring(r.bottom - r.top) + ((info.dwFlags & MONITORINFOF_PRIMARY) ? L", main)" : L")");
    reinterpret_cast<std::vector<Source>*>(param)->push_back({ monitor, nullptr, std::move(label), nullptr });
    return TRUE;
}

// The windows a person would name: what Alt+Tab shows.
bool IsUserWindow(HWND window)
{
    if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId()) return false;
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((style & WS_EX_TOOLWINDOW) || ((style & WS_EX_NOACTIVATE) && !(style & WS_EX_APPWINDOW))) return false;
    if (window == GetShellWindow()) return false;
    DWORD cloaked = 0;
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    return !cloaked;
}

BOOL CALLBACK AddWindow(HWND window, LPARAM param)
{
    wchar_t title[256];
    if (IsUserWindow(window) && GetWindowTextW(window, title, ARRAYSIZE(title)))
        reinterpret_cast<std::vector<Source>*>(param)->push_back({ nullptr, window, title, nullptr });
    return TRUE;
}
}

bool Source::SameAs(const Source& o) const
{
    if (camera && o.camera) return camera->Link() == o.camera->Link();
    return monitor == o.monitor && window == o.window && !camera && !o.camera;
}

std::vector<Source> ListSources()
{
    std::vector<Source> all;
    EnumDisplayMonitors(nullptr, nullptr, AddMonitor, reinterpret_cast<LPARAM>(&all));
    // By number, so that 10 comes after 9.
    const auto number = [](const Source& s) { return wcstoul(s.label.c_str() + wcslen(L"Monitor "), nullptr, 10); };
    std::sort(all.begin(), all.end(), [&](auto& a, auto& b) { return number(a) < number(b); });
    EnumWindows(AddWindow, reinterpret_cast<LPARAM>(&all));
    auto cameras = ListCameras();
    std::vector<std::wstring> names;
    for (const auto& camera : cameras) names.push_back(camera->Name());
    const auto labels = CameraLabels(names);
    for (size_t i = 0; i < cameras.size(); ++i) all.push_back({ nullptr, nullptr, labels[i], std::move(cameras[i]) });
    return all;
}

bool Exists(const Source& source)
{
    if (source.camera) return !source.camera->Gone();
    if (source.window) return IsWindow(source.window);
    MONITORINFO info{ sizeof(info) };
    return GetMonitorInfoW(source.monitor, &info);
}

}
