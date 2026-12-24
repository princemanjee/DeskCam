// DeskCam: the tray icon, its menu, and what the menu does.
#include "app/engine.h"
#include "app/ids.h"
#include "app/instance.h"
#include "app/picker.h"
#include "app/setup.h"
#include "app/virtual_camera.h"

#include <shellapi.h>

#include <atomic>
#include <memory>
#include <string>

using namespace deskcam;

namespace {
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kSourceGoneMessage = WM_APP + 2;
constexpr UINT kOpenPickerMessage = WM_APP + 3; // Sent by a second start of DeskCam.
constexpr Size k720p{ 1280, 720 };
constexpr Size k1080p{ 1920, 1080 };

class App {
public:
    int Run(HINSTANCE instance);

private:
    static LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM wp, LPARAM lp);
    LRESULT Handle(HWND window, UINT message, WPARAM wp, LPARAM lp);

    void ShowIcon();
    void Balloon(const wchar_t* title, const std::wstring& text);
    void Menu();
    void Choose();
    void StartCamera();
    void StopCamera();
    void SetSize(Size size);
    void ToggleTitleBar();
    void Quit();

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    UINT taskbarCreated_ = 0;
    std::wstring userSid_;
    Size size_ = k720p;
    std::atomic<bool> hideTitleBar_ = true; // Before engine_, which reads it.
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<VirtualCamera> camera_;
};
App g_app;

std::wstring Shorten(std::wstring text, size_t max)
{
    if (text.size() > max) text = text.substr(0, max - 1) + L"\u2026";
    return text;
}

std::wstring MenuText(const std::wstring& text)
{
    std::wstring out;
    for (wchar_t c : text) out += c == L'&' ? L"&&" : std::wstring(1, c);
    return out;
}

DWORD LoadSetting(const wchar_t* name, DWORD otherwise)
{
    DWORD value = 0, bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, g_instance->settingsKey, name, RRF_RT_REG_DWORD, nullptr, &value, &bytes)
        ? otherwise : value;
}

void SaveSetting(const wchar_t* name, DWORD value)
{
    RegSetKeyValueW(HKEY_CURRENT_USER, g_instance->settingsKey, name, REG_DWORD, &value, sizeof(value));
}

constexpr wchar_t kHeightSetting[] = L"Height";
constexpr wchar_t kHideTitleBarSetting[] = L"HideTitleBar";

Size LoadSize()
{
    return LoadSetting(kHeightSetting, k720p.height) == k1080p.height ? k1080p : k720p;
}

void SaveSize(Size size) { SaveSetting(kHeightSetting, size.height); }

int App::Run(HINSTANCE instance)
{
    instance_ = instance;
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    winrt::check_hresult(MFStartup(MF_VERSION));

    if (!IsInstalled()) {
        const int answer = MessageBoxW(nullptr,
            L"DeskCam needs a one-time setup to add its camera to Windows.\n\n"
            L"It copies one file to Program Files and registers it. Windows may ask for administrator rights.\n\nSet it up now?",
            L"DeskCam", MB_OKCANCEL | MB_ICONINFORMATION);
        if (answer != IDOK) return 0;
        const HRESULT hr = RunElevated(L"--install");
        if (FAILED(hr) || !IsInstalled()) {
            MessageBoxW(nullptr, (L"The setup did not finish.\n\n" + std::wstring(winrt::hresult_error(hr).message())).c_str(),
                L"DeskCam", MB_OK | MB_ICONERROR);
            return 1;
        }
    }

    userSid_ = g_instance == &kTestInstance ? LogonSid() : CurrentUserSid();
    size_ = LoadSize();
    hideTitleBar_ = LoadSetting(kHideTitleBarSetting, 1) != 0;
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW c{ sizeof(c) };
    c.lpfnWndProc = Proc;
    c.hInstance = instance;
    c.lpszClassName = g_instance->trayClass;
    RegisterClassExW(&c);
    window_ = CreateWindowExW(0, g_instance->trayClass, L"DeskCam", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!window_) return 1;

    engine_ = std::make_unique<Engine>(userSid_, hideTitleBar_, [window = window_] { PostMessageW(window, kSourceGoneMessage, 0, 0); });
    ShowIcon();
    Choose();

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (PickerMessage(message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    engine_ = nullptr;
    MFShutdown();
    return 0;
}

LRESULT CALLBACK App::Proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    return g_app.Handle(window, message, wp, lp);
}

LRESULT App::Handle(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (taskbarCreated_ && message == taskbarCreated_) { // Explorer was restarted.
        ShowIcon();
        return 0;
    }
    switch (message) {
    case kTrayMessage:
        if (LOWORD(lp) == WM_CONTEXTMENU || LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT) Menu();
        return 0;
    case kSourceGoneMessage:
        ShowIcon();
        Balloon(L"The source was closed", L"The camera shows black. Choose another source from the DeskCam menu.");
        return 0;
    case kOpenPickerMessage:
        Choose();
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDM_CHOOSE: Choose(); break;
        case IDM_TOGGLE: camera_ ? StopCamera() : StartCamera(); break;
        case IDM_720P: SetSize(k720p); break;
        case IDM_1080P: SetSize(k1080p); break;
        case IDM_HIDE_TITLE_BAR: ToggleTitleBar(); break;
        case IDM_QUIT: Quit(); break;
        }
        return 0;
    case WM_ENDSESSION:
        if (wp) StopCamera();
        return 0;
    case WM_CLOSE:
        Quit();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

NOTIFYICONDATAW IconData(HWND window)
{
    NOTIFYICONDATAW d{ sizeof(d) };
    d.hWnd = window;
    d.uID = 1;
    return d;
}

// Adds the icon or, when it is there, updates its tooltip.
void App::ShowIcon()
{
    auto d = IconData(window_);
    d.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    d.uCallbackMessage = kTrayMessage;
    d.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_DESKCAM));
    const auto source = engine_->CurrentSource();
    const std::wstring tip = L"DeskCam: " + (!camera_ ? L"off" : source ? Shorten(source->label, 100) : L"no source");
    wcsncpy_s(d.szTip, tip.c_str(), _TRUNCATE);
    if (!Shell_NotifyIconW(NIM_MODIFY, &d)) {
        Shell_NotifyIconW(NIM_ADD, &d);
        d.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &d);
    }
}

void App::Balloon(const wchar_t* title, const std::wstring& text)
{
    auto d = IconData(window_);
    d.uFlags = NIF_INFO;
    d.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(d.szInfoTitle, title, _TRUNCATE);
    wcsncpy_s(d.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &d);
}

void App::Menu()
{
    const auto source = engine_->CurrentSource();
    HMENU sizes = CreatePopupMenu();
    AppendMenuW(sizes, MF_STRING, IDM_720P, L"1280 x 720");
    AppendMenuW(sizes, MF_STRING, IDM_1080P, L"1920 x 1080");
    CheckMenuRadioItem(sizes, IDM_720P, IDM_1080P, size_ == k1080p ? IDM_1080P : IDM_720P, MF_BYCOMMAND);

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, source ? MenuText(Shorten(source->label, 50)).c_str() : L"No source");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_CHOOSE, L"Choose source...");
    AppendMenuW(menu, MF_STRING | (source || camera_ ? 0 : MF_GRAYED), IDM_TOGGLE, camera_ ? L"Stop camera" : L"Start camera");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sizes), L"Resolution");
    AppendMenuW(menu, MF_STRING | (hideTitleBar_ ? MF_CHECKED : 0), IDM_HIDE_TITLE_BAR, L"Hide title bar");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_QUIT, L"Quit");
    SetMenuDefaultItem(menu, IDM_CHOOSE, FALSE);

    POINT at;
    GetCursorPos(&at);
    SetForegroundWindow(window_); // So that a click elsewhere closes the menu.
    TrackPopupMenuEx(menu, TPM_RIGHTBUTTON, at.x, at.y, window_, nullptr);
    PostMessageW(window_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void App::Choose()
{
    OpenPicker(instance_, engine_->CurrentSource(), hideTitleBar_, [this](Source source) {
        engine_->SetSource(std::move(source));
        if (!camera_) StartCamera();
        ShowIcon();
    });
}

void App::StartCamera()
{
    try {
        camera_ = std::make_unique<VirtualCamera>(userSid_, size_);
    } catch (const winrt::hresult_error& e) {
        std::wstring text = L"Windows could not start the DeskCam camera.\n\n" + std::wstring(e.message());
        if (e.code() == E_ACCESSDENIED)
            text += L"\n\nCheck Settings > Privacy & security > Camera: camera access and "
                    L"\"Let desktop apps access your camera\" must be on.";
        MessageBoxW(nullptr, text.c_str(), L"DeskCam", MB_OK | MB_ICONERROR);
    }
    ShowIcon();
}

void App::StopCamera()
{
    camera_ = nullptr;
    ShowIcon();
}

void App::SetSize(Size size)
{
    if (size == size_) return;
    size_ = size;
    SaveSize(size);
    if (camera_) {
        StopCamera();
        StartCamera();
    }
}

// The engine and an open picker see the change at their next frame.
void App::ToggleTitleBar()
{
    hideTitleBar_ = !hideTitleBar_;
    SaveSetting(kHideTitleBarSetting, hideTitleBar_);
}

void App::Quit()
{
    ClosePicker();
    camera_ = nullptr;
    auto d = IconData(window_);
    Shell_NotifyIconW(NIM_DELETE, &d);
    DestroyWindow(window_);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    int count = 0;
    wchar_t** words = CommandLineToArgvW(GetCommandLineW(), &count);
    const std::wstring option = count > 1 ? words[1] : L"";
    LocalFree(words);
    if (option == L"--install" || option == L"--uninstall") {
        if (!IsElevated()) return RunElevated(option.c_str());
        return option == L"--install" ? Install() : Uninstall();
    }
    if (option == kTestCopyOption) g_instance = &kTestInstance;

    CreateMutexW(nullptr, TRUE, g_instance->mutex);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND running = FindWindowW(g_instance->trayClass, nullptr)) {
            DWORD process = 0;
            GetWindowThreadProcessId(running, &process);
            AllowSetForegroundWindow(process);
            PostMessageW(running, kOpenPickerMessage, 0, 0);
        }
        return 0;
    }

    try {
        return g_app.Run(instance);
    } catch (const winrt::hresult_error& e) {
        MessageBoxW(nullptr, e.message().c_str(), L"DeskCam", MB_OK | MB_ICONERROR);
        return 1;
    }
}
