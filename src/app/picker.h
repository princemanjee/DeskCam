#pragma once
#include "app/sources.h"
#include "core/geometry.h"

#include <atomic>
#include <functional>
#include <optional>

namespace deskcam {

// Opens the source picker, or brings the open one to the front.
// The preview follows `hideTitleBar`, also when it changes. A camera is opened for a picture of `frame`, the size
// that DeskCam makes, so that it need not open again when it is chosen.
// `chosen` runs when the person presses "Use this source".
void OpenPicker(HINSTANCE instance, const std::optional<Source>& current,
    const std::atomic<bool>& hideTitleBar, const std::atomic<Size>& frame, std::function<void(Source)> chosen);

// Reads the list again, if the picker is open. True when it was.
bool RefreshPicker();

void ClosePicker();

// For the message loop: keyboard handling. True when the message was used.
bool PickerMessage(MSG& message);

}
