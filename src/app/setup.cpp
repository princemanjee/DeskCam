#include "app/setup.h"

#include "app/instance.h"
#include "core/camera_ids.h"

#include <shellapi.h>
#include <shlobj.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace deskcam {

namespace {
constexpr wchar_t kDllName[] = L"deskcam_source.dll";

std::wstring ClassKey(const wchar_t* clsid) { return std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + clsid; }

fs::path ProgramPath()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
        if (n < path.size()) {
            path.resize(n);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

fs::path InstallFolder()
{
    PWSTR folder = nullptr;
    fs::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &folder))) result = fs::path(folder) / g_instance->setupFolder;
    CoTaskMemFree(folder);
    return result;
}

bool SameContent(const fs::path& a, const fs::path& b)
{
    std::error_code error;
    if (fs::file_size(a, error) != fs::file_size(b, error) || error) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    return std::equal(std::istreambuf_iterator<char>(fa), {}, std::istreambuf_iterator<char>(fb), {});
}

HRESULT SetText(const std::wstring& key, const wchar_t* name, const std::wstring& value)
{
    return HRESULT_FROM_WIN32(RegSetKeyValueW(HKEY_LOCAL_MACHINE, key.c_str(), name, REG_SZ,
        value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t))));
}

// The camera service may have the DLL loaded. A loaded DLL cannot be deleted, but it
// can be renamed, and Windows deletes it at the next restart.
HRESULT MoveAway(const fs::path& file)
{
    if (!fs::exists(file)) return S_OK;
    if (DeleteFileW(file.c_str())) return S_OK;
    const fs::path old = file.wstring() + L"." + std::to_wstring(GetTickCount64()) + L".old";
    if (!MoveFileExW(file.c_str(), old.c_str(), 0)) return HRESULT_FROM_WIN32(GetLastError());
    MoveFileExW(old.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return S_OK;
}

void DeleteOldCopies(const fs::path& folder)
{
    std::error_code error;
    for (auto& entry : fs::directory_iterator(folder, error))
        if (entry.path().extension() == L".old") DeleteFileW(entry.path().c_str());
}
}

bool IsInstalled()
{
    wchar_t path[MAX_PATH];
    DWORD size = sizeof(path);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, (ClassKey(kSourceClsidText) + L"\\InprocServer32").c_str(), nullptr, RRF_RT_REG_SZ, nullptr, path, &size))
        return false;
    return SameContent(path, ProgramPath().replace_filename(kDllName));
}

HRESULT Install()
{
    const fs::path folder = InstallFolder();
    const fs::path target = folder / kDllName;
    std::error_code error;
    fs::create_directories(folder, error);
    if (error) return HRESULT_FROM_WIN32(error.value());
    DeleteOldCopies(folder);

    HRESULT hr = MoveAway(target);
    if (SUCCEEDED(hr) && !CopyFileW(ProgramPath().replace_filename(kDllName).c_str(), target.c_str(), TRUE))
        hr = HRESULT_FROM_WIN32(GetLastError());
    const std::wstring key = ClassKey(g_instance->setupClsid);
    if (SUCCEEDED(hr)) hr = SetText(key, nullptr, L"DeskCam camera source");
    if (SUCCEEDED(hr)) hr = SetText(key + L"\\InprocServer32", nullptr, target.wstring());
    if (SUCCEEDED(hr)) hr = SetText(key + L"\\InprocServer32", L"ThreadingModel", L"Both");
    return hr;
}

HRESULT Uninstall()
{
    const LSTATUS status = RegDeleteTreeW(HKEY_LOCAL_MACHINE, ClassKey(g_instance->setupClsid).c_str());
    if (status && status != ERROR_FILE_NOT_FOUND) return HRESULT_FROM_WIN32(status);
    const fs::path folder = InstallFolder();
    if (!fs::exists(folder)) return S_OK;
    DeleteOldCopies(folder);
    const HRESULT hr = MoveAway(folder / kDllName);
    if (!RemoveDirectoryW(folder.c_str())) MoveFileExW(folder.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return hr;
}

HRESULT RunElevated(const wchar_t* option)
{
    const auto program = ProgramPath();
    SHELLEXECUTEINFOW info{ sizeof(info) };
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = program.c_str();
    info.lpParameters = option;
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) return HRESULT_FROM_WIN32(GetLastError());
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = DWORD(E_FAIL);
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return HRESULT(code);
}

bool IsElevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    const bool known = GetTokenInformation(token, TokenElevation, &elevation, size, &size);
    CloseHandle(token);
    return known && elevation.TokenIsElevated;
}

}
