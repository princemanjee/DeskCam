#pragma once
#include "app/sources.h"

#include <functional>
#include <optional>

namespace deskcam {

// Opens the source picker, or brings the open one to the front.
// `chosen` runs when the person presses "Use this source".
void OpenPicker(HINSTANCE instance, const std::optional<Source>& current, std::function<void(Source)> chosen);

void ClosePicker();

// For the message loop: keyboard handling. True when the message was used.
bool PickerMessage(MSG& message);

}
