// The cameras that Windows lists, and how Media Foundation opens one.
#pragma once
#include "app/camera.h"

#include <functional>
#include <memory>
#include <vector>

namespace deskcam {

// Every camera but DeskCam's own. The same camera is the same object as long as it stays plugged in. One that is
// missing now is taken away. Empty when Windows gives no list, and then none is taken away.
std::vector<std::shared_ptr<Camera>> ListCameras();

// `changed` runs on some thread when any camera has another state, or is gone.
void OnCameraChange(std::function<void()> changed);

// At the end, when nobody uses a camera: waits until all are closed. False when one hangs.
bool CloseCameras(DWORD ms);

}
