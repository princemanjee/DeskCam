// The About dialog: what DeskCam is, its version and a link to its page.
#pragma once
#include <windows.h>

namespace deskcam {

// Opens the dialog, or brings the open one to the front. It is not modal, so the picture and the tray go on.
void OpenAbout(HINSTANCE instance);

void CloseAbout();

// For the message loop: keyboard handling. True when the message was used.
bool AboutMessage(MSG& message);

}
