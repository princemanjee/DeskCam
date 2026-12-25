// DeskCam: the tray icon, its menu, and what the menu does.
#include "app/receiver.h" // First: winsock2.h must come before windows.h.

#include "app/about.h"
#include "app/engine.h"
#include "app/ids.h"
#include "app/instance.h"
#include "app/picker.h"
#include "app/question.h"
#include "app/setup.h"
#include "app/virtual_camera.h"

#include <shellapi.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

using namespace deskcam;

namespace {
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kSourceGoneMessage = WM_APP + 2;
constexpr UINT kOpenPickerMessage = WM_APP + 3; // Sent by a second start of DeskCam.
constexpr UINT kReceiverMessage = WM_APP + 4;   // The receiver has another status.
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
    void StartReceiving();
    void StopReceiving();
    void ReceiverChanged();
    void ForgetMachine(size_t index);
    void Quit();

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    UINT taskbarCreated_ = 0;
    std::wstring userSid_;
    Size size_ = k720p;
    std::atomic<bool> hideTitleBar_ = true; // Before engine_, which reads it.
    Feed feed_;
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<VirtualCamera> camera_;
    std::unique_ptr<Receiver> receiver_; // Only while "Receive from my machines" is on. Never saved.
    ReceiverStatus received_;            // The last status that was shown.
    std::unique_ptr<Question> question_; // While a machine waits for the owner's answer.
    std::vector<Machine> menuMachines_;  // As listed in the open menu.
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

    userSid_ = g_instance == &kNormalInstance ? CurrentUserSid() : LogonSid();
    size_ = LoadSize();
    feed_.SetIdleSize(size_);
    hideTitleBar_ = LoadSetting(kHideTitleBarSetting, 1) != 0;
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW c{ sizeof(c) };
    c.lpfnWndProc = Proc;
    c.hInstance = instance;
    c.lpszClassName = g_instance->trayClass;
    RegisterClassExW(&c);
    window_ = CreateWindowExW(0, g_instance->trayClass, L"DeskCam", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    if (!window_) return 1;

    engine_ = std::make_unique<Engine>(userSid_, hideTitleBar_, feed_, [window = window_] { PostMessageW(window, kSourceGoneMessage, 0, 0); });
    ShowIcon();
    Choose();

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (PickerMessage(message) || AboutMessage(message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    question_ = nullptr;
    receiver_ = nullptr;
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
        if (LOWORD(lp) == NIN_BALLOONSHOW) {
            const auto shown = reinterpret_cast<UINT_PTR>(GetPropW(window, kNotificationsShown));
            SetPropW(window, kNotificationsShown, reinterpret_cast<HANDLE>(shown + 1));
        }
        if (LOWORD(lp) == WM_CONTEXTMENU || LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT) Menu();
        return 0;
    case kReceiverMessage:
        ReceiverChanged();
        return 0;
    case kSourceGoneMessage:
        ShowIcon();
        if (receiver_) return 0; // The camera shows another picture.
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
        case IDM_RECEIVE: receiver_ ? StopReceiving() : StartReceiving(); break;
        case IDM_ABOUT: OpenAbout(instance_); break;
        case IDM_QUIT: Quit(); break;
        default:
            if (LOWORD(wp) >= IDM_FORGET_FIRST && LOWORD(wp) <= IDM_FORGET_LAST) ForgetMachine(LOWORD(wp) - IDM_FORGET_FIRST);
        }
        return 0;
    case WM_POWERBROADCAST:
        if (receiver_ && wp == PBT_APMSUSPEND) receiver_->Sleep();
        if (receiver_ && wp == PBT_APMRESUMEAUTOMATIC) receiver_->Wake();
        return TRUE;
    case WM_ENDSESSION:
        if (wp) {
            StopReceiving();
            StopCamera();
        }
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
    const std::wstring tip = L"DeskCam: " + (!camera_ ? L"off" : receiver_ ? Shorten(StatusLines(received_).front(), 100)
        : source ? Shorten(source->label, 100) : L"no source");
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
    if (receiver_)
        for (const auto& line : StatusLines(receiver_->Status())) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, MenuText(line).c_str());
    else
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, source ? MenuText(Shorten(source->label, 50)).c_str() : L"No source");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_CHOOSE, L"Choose source...");
    AppendMenuW(menu, MF_STRING | (source || camera_ || receiver_ ? 0 : MF_GRAYED), IDM_TOGGLE, camera_ ? L"Stop camera" : L"Start camera");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sizes), L"Resolution");
    AppendMenuW(menu, MF_STRING | (hideTitleBar_ ? MF_CHECKED : 0), IDM_HIDE_TITLE_BAR, L"Hide title bar");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (receiver_ ? MF_CHECKED : 0), IDM_RECEIVE, L"Receive from my machines");
    menuMachines_ = Machines(g_instance->settingsKey).All();
    if (!menuMachines_.empty()) {
        HMENU machines = CreatePopupMenu();
        for (size_t i = 0; i < menuMachines_.size() && i <= IDM_FORGET_LAST - IDM_FORGET_FIRST; ++i)
            AppendMenuW(machines, MF_STRING, IDM_FORGET_FIRST + i, MenuText(L"Remove " + ShownName(menuMachines_[i].name)).c_str());
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(machines), L"Allowed machines");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_ABOUT, L"About DeskCam");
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
        engine_->SetSource(std::move(source)); // First, or StopReceiving would take the camera out of a running call.
        StopReceiving(); // The camera has one picture: the last one that was asked for.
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
    feed_.SetIdleSize(size);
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

// The camera shows what an allowed machine sends, and black until then.
void App::StartReceiving()
{
    if (receiver_) return;
    ClosePicker();
    ReceiverOptions options;
    if (const wchar_t* stand_in = g_instance->tailscaleForTests) {
        options.tailscale = TailscaleCommand(ProgramFolder() + stand_in);
        options.loopback = true;
    } else {
        options.tailscale = TailscaleCommand(TailscalePath());
    }
    received_ = {};
    receiver_ = std::make_unique<Receiver>(std::move(options), Machines(g_instance->settingsKey), feed_,
        [window = window_] { PostMessageW(window, kReceiverMessage, 0, 0); });
    engine_->SetReceiving(true);
    if (!camera_) StartCamera();
    ShowIcon();
}

// Back to the source on this PC.
void App::StopReceiving()
{
    if (!receiver_) return;
    question_ = nullptr;
    receiver_ = nullptr;
    engine_->SetReceiving(false);
    if (!engine_->CurrentSource()) StopCamera(); // It would only be black.
    ShowIcon();
}

void App::ReceiverChanged()
{
    if (!receiver_) return; // Posted before it was switched off.
    using enum ReceiverStatus::State;
    const ReceiverStatus before = std::exchange(received_, receiver_->Status());
    if (received_.question != before.question) {
        question_ = nullptr;
        if (received_.question)
            question_ = std::make_unique<Question>(g_instance->cameraName, received_.name,
                [receiver = receiver_.get(), id = received_.question](bool allow) { receiver->Answer(id, allow); });
    }
    if (before.state == Connected && received_.state != Connected)
        Balloon(L"The picture ended", L"The camera shows black. " + received_.reason);
    ShowIcon();
}

void App::ForgetMachine(size_t index)
{
    if (index >= menuMachines_.size()) return;
    const std::string id = menuMachines_[index].id;
    if (receiver_) receiver_->Forget(id);
    else Machines(g_instance->settingsKey).Remove(id);
}

void App::Quit()
{
    ClosePicker();
    CloseAbout();
    question_ = nullptr;
    receiver_ = nullptr;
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
    const std::wstring option = count > 1 ? words[1] : L"", second = count > 2 ? words[2] : L"";
    LocalFree(words);
    const bool testCopy = option == kTestCopyOption;
    if (testCopy) g_instance = second == kRealTailscaleOption ? &kTestInstanceWithTailscale : &kTestInstance;
    if (const auto& setup = testCopy ? second : option; setup == L"--install" || setup == L"--uninstall") {
        if (!IsElevated()) return RunElevated((testCopy ? option + L" " + setup : setup).c_str());
        return setup == L"--install" ? Install() : Uninstall();
    }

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
