#include "app/question.h"

#include "app/ids.h"

#include <commctrl.h>

namespace deskcam {

Question::Question(std::wstring title, std::wstring machine, std::function<void(bool)> answered)
    : title_(std::move(title)), machine_(std::move(machine)), answered_(std::move(answered)), thread_([this] { Show(); })
{
}

Question::~Question()
{
    takenBack_ = true; // The window looks at this five times a second.
    thread_.join();
}

HRESULT CALLBACK Question::Event(HWND window, UINT message, WPARAM, LPARAM, LONG_PTR self)
{
    const auto question = reinterpret_cast<Question*>(self);
    if (message == TDN_CREATED) SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (message == TDN_TIMER && question->takenBack_) SendMessageW(window, TDM_CLICK_BUTTON, IDC_REFUSE, 0);
    return S_OK;
}

void Question::Show()
{
    const std::wstring ask = L"Let " + machine_ + L" send its picture to this PC?";
    const TASKDIALOG_BUTTON buttons[] = { { IDC_ALLOW, L"Allow" }, { IDC_REFUSE, L"Refuse" } };
    TASKDIALOGCONFIG config{ sizeof(config) };
    config.dwFlags = TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION;
    config.pszWindowTitle = title_.c_str();
    config.pszMainInstruction = ask.c_str();
    config.pszContent = L"Your apps then see its picture as the DeskCam camera whenever you switch on Receive. "
                        L"DeskCam does not ask again for this machine; you can remove it in the DeskCam menu.";
    config.cButtons = ARRAYSIZE(buttons);
    config.pButtons = buttons;
    config.nDefaultButton = IDC_REFUSE;
    config.pfCallback = Event;
    config.lpCallbackData = reinterpret_cast<LONG_PTR>(this);
    int pressed = 0;
    // Closed without an answer, or not shown at all: the safe answer.
    if (FAILED(TaskDialogIndirect(&config, &pressed, nullptr, nullptr))) pressed = IDC_REFUSE;
    if (!takenBack_) answered_(pressed == IDC_ALLOW);
}

}
