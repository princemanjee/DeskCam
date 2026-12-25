// DeskCam: the tray icon, its menu, and what the menu does.
#include "app/receiver.h" // First: winsock2.h must come before windows.h.

#include "app/about.h"
#include "app/cameras.h"
#include "app/engine.h"
#include "app/feed_sender.h"
#include "app/ids.h"
#include "app/instance.h"
#include "app/live_picture.h"
#include "app/picker.h"
#include "app/question.h"
#include "app/setup.h"
#include "app/virtual_camera.h"

#include <dbt.h>
#include <ks.h>
#include <ksmedia.h>
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <vector>

using namespace deskcam;

namespace {
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kSourceGoneMessage = WM_APP + 2;
constexpr UINT kOpenPickerMessage = WM_APP + 3; // Sent by a second start of DeskCam.
constexpr UINT kReceiverMessage = WM_APP + 4;   // The receiver has another status.
constexpr UINT kSenderMessage = WM_APP + 5;     // The sender has another status.
constexpr UINT kCameraMessage = WM_APP + 6;     // A camera of this PC has another state.
constexpr UINT_PTR kDevicesTimer = 1;           // Windows tells of one camera with several messages.
constexpr UINT kDevicesMs = 100;
constexpr DWORD kCloseCamerasMs = 3000;
constexpr auto kMachinesWait = std::chrono::milliseconds(1500); // For Tailscale's answer when "Send to" opens.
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
    void AskForMachines();
    void FillSendTo();
    void SendTo(size_t index);
    void StopSending();
    void SenderChanged();
    void SourceGone(bool wasCamera);
    void CameraChanged();
    void Quit();

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    UINT taskbarCreated_ = 0;
    std::wstring userSid_;
    std::atomic<Size> size_ = k720p;
    bool cameraTold_ = false; // The owner was told that the chosen camera gives no picture.
    std::atomic<bool> hideTitleBar_ = true; // Before engine_, which reads it.
    Feed feed_;
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<VirtualCamera> camera_;
    std::unique_ptr<Receiver> receiver_; // Only while "Receive from my machines" is on. Never saved.
    ReceiverStatus received_;            // The last status that was shown.
    std::unique_ptr<Question> question_; // While a machine waits for the owner's answer.
    std::vector<Machine> menuMachines_;  // As listed in the open menu.

    std::unique_ptr<FeedSender> sender_; // Only while DeskCam sends. Never saved.
    std::wstring notSending_;            // Why it stopped by itself, until the next time.
    std::vector<Peer> menuPeers_;        // As listed under "Send to" in the open menu.
    HMENU sendMenu_ = nullptr;           // "Send to" in the open menu.
    const winrt::handle quitting_{ CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    std::future<Peers> peers_;           // Tailscale's answer for it.
};
App g_app;

std::wstring Shorten(std::wstring text, size_t max)
{
    if (text.size() > max) text = text.substr(0, max - 1) + L"\u2026";
    return text;
}

// The name of the source, or what is wrong with it.
std::wstring SourceLine(const std::optional<Source>& source, size_t max)
{
    const auto problem = source && source->camera ? source->camera->Problem() : L"";
    return !problem.empty() ? problem : source ? Shorten(source->label, max) : L"No source";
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

    if (!g_instance->withoutCamera && !IsInstalled()) {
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

    // The name of the memory that the camera reads, so every copy that runs needs another one that is its own.
    userSid_ = g_instance == &kNormalInstance ? CurrentUserSid() : g_instance == &kSecondTestInstance ? L"S-1-5-4" /* interactive users */ : LogonSid();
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

    engine_ = std::make_unique<Engine>(userSid_, hideTitleBar_, feed_, [window = window_](const Source& gone) { PostMessageW(window, kSourceGoneMessage, gone.camera != nullptr, 0); });
    OnCameraChange([window = window_] { PostMessageW(window, kCameraMessage, 0, 0); });
    DEV_BROADCAST_DEVICEINTERFACE_W cameras{ sizeof(cameras), DBT_DEVTYP_DEVICEINTERFACE, 0, KSCATEGORY_VIDEO_CAMERA };
    const HDEVNOTIFY devices = RegisterDeviceNotificationW(window_, &cameras, DEVICE_NOTIFY_WINDOW_HANDLE);
    ShowIcon();
    Choose();

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (PickerMessage(message) || AboutMessage(message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    question_ = nullptr;
    sender_ = nullptr;
    receiver_ = nullptr;
    engine_ = nullptr;
    if (devices) UnregisterDeviceNotification(devices);
    if (CloseCameras(kCloseCamerasMs)) MFShutdown(); // Not under a camera that hangs; it ends with the process.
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
    case kSenderMessage:
        SenderChanged();
        return 0;
    case kSourceGoneMessage:
        SourceGone(wp != 0);
        return 0;
    case kCameraMessage:
        CameraChanged();
        return 0;
    case WM_DEVICECHANGE:
        if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) SetTimer(window, kDevicesTimer, kDevicesMs, nullptr);
        return TRUE;
    case WM_TIMER:
        if (wp != kDevicesTimer) break;
        KillTimer(window, kDevicesTimer);
        if (!RefreshPicker()) ListCameras(); // Either way, the engine sees that its camera was unplugged.
        return 0;
    case WM_INITMENUPOPUP:
        if (sendMenu_ && reinterpret_cast<HMENU>(wp) == sendMenu_) FillSendTo();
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
        case IDM_STOP_SENDING: StopSending(); break;
        case IDM_ABOUT: OpenAbout(instance_); break;
        case IDM_QUIT: Quit(); break;
        default:
            if (LOWORD(wp) >= IDM_SEND_FIRST && LOWORD(wp) <= IDM_SEND_LAST) SendTo(LOWORD(wp) - IDM_SEND_FIRST);
            if (LOWORD(wp) >= IDM_FORGET_FIRST && LOWORD(wp) <= IDM_FORGET_LAST) ForgetMachine(LOWORD(wp) - IDM_FORGET_FIRST);
        }
        return 0;
    case WM_POWERBROADCAST:
        if (receiver_ && wp == PBT_APMSUSPEND) receiver_->Sleep();
        if (receiver_ && wp == PBT_APMRESUMEAUTOMATIC) receiver_->Wake();
        if (sender_ && wp == PBT_APMSUSPEND) sender_->Sleep();
        if (sender_ && wp == PBT_APMRESUMEAUTOMATIC) sender_->Wake();
        return TRUE;
    case WM_ENDSESSION:
        if (wp) {
            StopSending();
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
    d.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(sender_ ? IDI_SENDING : IDI_DESKCAM));
    const auto source = engine_->CurrentSource();
    const size_t room = sender_ ? 50 : 100;
    std::wstring tip = L"DeskCam: " + (!camera_ ? L"off" : receiver_ ? Shorten(StatusLines(received_).front(), room)
        : source ? Shorten(SourceLine(source, room), room) : L"no source");
    if (sender_) tip += L"\n" + Shorten(StatusLine(sender_->Status()), 60);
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
    CheckMenuRadioItem(sizes, IDM_720P, IDM_1080P, size_.load() == k1080p ? IDM_1080P : IDM_720P, MF_BYCOMMAND);

    HMENU menu = CreatePopupMenu();
    if (receiver_)
        for (const auto& line : StatusLines(receiver_->Status())) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, MenuText(line).c_str());
    else
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, MenuText(SourceLine(source, 50)).c_str());
    if (sender_) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, MenuText(StatusLine(sender_->Status())).c_str());
        if (receiver_) // The source is not the first line then.
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, (L"It gets: " + (source ? MenuText(SourceLine(source, 50)) : L"black, no source")).c_str());
    } else if (!notSending_.empty()) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, MenuText(L"Not sending: " + notSending_).c_str());
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_CHOOSE, L"Choose source...");
    AppendMenuW(menu, MF_STRING | (source || camera_ || receiver_ ? 0 : MF_GRAYED), IDM_TOGGLE, camera_ ? L"Stop camera" : L"Start camera");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sizes), L"Resolution");
    AppendMenuW(menu, MF_STRING | (hideTitleBar_ ? MF_CHECKED : 0), IDM_HIDE_TITLE_BAR, L"Hide title bar");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (sender_) {
        AppendMenuW(menu, MF_STRING, IDM_STOP_SENDING, L"Stop sending");
    } else {
        AskForMachines(); // The answer is there when the submenu opens.
        sendMenu_ = CreatePopupMenu();
        AppendMenuW(sendMenu_, MF_STRING | MF_GRAYED, 0, L"Looking for your machines...");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sendMenu_), L"Send to");
    }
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
    sendMenu_ = nullptr;
    DestroyMenu(menu);
}

namespace {
Tailscale TailscaleHere()
{
    const wchar_t* stand_in = g_instance->tailscaleForTests;
    return TailscaleCommand(stand_in ? ProgramFolder() + stand_in : TailscalePath());
}
}

// Tailscale takes some tens of milliseconds, or 5 seconds when it hangs, so the menu does not wait for it.
void App::AskForMachines()
{
    using namespace std::chrono_literals;
    if (peers_.valid() && peers_.wait_for(0s) != std::future_status::ready) return; // Still asking since the last menu.
    peers_ = std::async(std::launch::async, [ask = TailscaleHere(), cancel = quitting_.get()] {
        return OwnMachines(AskTailscale(ask, L"status --json", cancel));
    });
}

void App::FillSendTo()
{
    if (!peers_.valid()) return; // It is filled already.
    const bool answered = peers_.wait_for(kMachinesWait) == std::future_status::ready;
    while (DeleteMenu(sendMenu_, 0, MF_BYPOSITION)) {}
    const auto say = [&](const std::wstring& text) { AppendMenuW(sendMenu_, MF_STRING | MF_GRAYED, 0, MenuText(text).c_str()); };
    if (!answered) return say(L"Tailscale does not answer. Open this menu again.");
    const Peers found = peers_.get();
    menuPeers_ = found.machines;
    if (found.refusal == "self-tagged") return say(L"This PC has a Tailscale tag, so it belongs to no user");
    if (!found.refusal.empty()) return say(L"Tailscale is not running");
    if (menuPeers_.empty()) return say(L"No other computer of yours in Tailscale");
    for (size_t i = 0; i < menuPeers_.size() && i <= IDM_SEND_LAST - IDM_SEND_FIRST; ++i) {
        const std::wstring name = ShownName(menuPeers_[i].name);
        if (menuPeers_[i].online) AppendMenuW(sendMenu_, MF_STRING, IDM_SEND_FIRST + i, MenuText(name).c_str());
        else say(name + L" (offline)");
    }
}

void App::Choose()
{
    OpenPicker(instance_, engine_->CurrentSource(), hideTitleBar_, size_, [this](Source source) {
        const auto before = engine_->CurrentSource();
        if (!before || !before->SameAs(source)) cameraTold_ = false;
        engine_->SetSource(std::move(source)); // First, or StopReceiving would take the camera out of a running call.
        // The camera has one picture: the last one that was asked for. While DeskCam sends, the source is for the
        // other machine, and receiving goes on.
        if (!sender_) StopReceiving();
        if (!camera_) StartCamera();
        ShowIcon();
    });
}

void App::StartCamera()
{
    if (g_instance->withoutCamera) return ShowIcon();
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
    if (size == size_.load()) return;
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
    options.tailscale = TailscaleHere();
    options.loopback = g_instance->tailscaleForTests != nullptr;
    options.port = g_instance->port;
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

// The other machine gets the source of this PC, while it uses the picture. What this PC receives is never sent on.
void App::SendTo(size_t index)
{
    if (sender_ || index >= menuPeers_.size()) return;
    SenderOptions options;
    options.tailscale = TailscaleHere();
    options.port = g_instance->otherPort;
    if (g_instance->tailscaleForTests) options.address = "127.0.0.1";
    notSending_.clear();
    sender_ = std::make_unique<FeedSender>(std::move(options), menuPeers_[index],
        std::make_unique<SourcePictures>([this] { return engine_->Current(); }, hideTitleBar_),
        [window = window_] { PostMessageW(window, kSenderMessage, 0, 0); });
    ShowIcon();
}

void App::StopSending()
{
    if (!sender_) return;
    sender_ = nullptr;
    ShowIcon();
}

void App::SenderChanged()
{
    if (!sender_) return; // Posted before it was switched off.
    const SenderStatus status = sender_->Status();
    if (status.state == SenderStatus::State::Off) {
        sender_ = nullptr;
        notSending_ = status.reason;
        Balloon(L"Sending has stopped", status.reason);
    }
    ShowIcon();
}

void App::SourceGone(bool wasCamera)
{
    ShowIcon();
    if (receiver_ && !sender_) return; // The camera shows another picture.
    Balloon(wasCamera ? L"The camera was unplugged" : L"The source was closed",
        std::wstring(sender_ ? L"Black is sent now." : L"The camera shows black.") + L" Choose another source from the DeskCam menu.");
}

// Told once, until the camera gives a picture again or another source is chosen.
void App::CameraChanged()
{
    ShowIcon();
    const auto source = engine_->CurrentSource();
    if (!source || !source->camera) return;
    if (source->camera->Now() == Camera::State::Live) cameraTold_ = false;
    const auto problem = source->camera->Problem();
    if (problem.empty() || cameraTold_ || (receiver_ && !sender_)) return;
    cameraTold_ = true;
    Balloon(L"No picture from the camera", problem);
}

void App::Quit()
{
    ClosePicker();
    SetEvent(quitting_.get());
    CloseAbout();
    question_ = nullptr;
    sender_ = nullptr;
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
    int port = 0;
    bool withoutCamera = false;
    for (int i = 3; i < count; ++i) {
        const std::wstring word = words[i];
        if (word == kPortOption && i + 1 < count) port = _wtoi(words[++i]);
        else if (word == kNoCameraOption) withoutCamera = true;
    }
    LocalFree(words);
    const bool testCopy = option == kTestCopyOption;
    if (testCopy)
        g_instance = second == kRealTailscaleOption ? &kTestInstanceWithTailscale : second == kSecondOption ? &kSecondTestInstance : &kTestInstance;
    if (g_instance == &kTestInstanceWithTailscale) {
        static Instance asked = kTestInstanceWithTailscale;
        if (port > 0 && port < 65536) asked.port = asked.otherPort = uint16_t(port);
        asked.withoutCamera = withoutCamera;
        g_instance = &asked;
    }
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
