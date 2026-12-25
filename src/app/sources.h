#pragma once
#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace deskcam {

class Camera;

// One monitor, one window or one camera. Exactly one of the three is set.
struct Source {
    HMONITOR monitor = nullptr;
    HWND window = nullptr;
    std::wstring label;
    std::shared_ptr<Camera> camera;

    bool SameAs(const Source& o) const;
};

// The source that the owner chose, and a number that is another one for every choice.
struct Chosen {
    std::optional<Source> source;
    unsigned version = 0;
};

// Monitors first, then windows from front to back, then cameras.
std::vector<Source> ListSources();

// False once the window is closed, or the monitor or camera is unplugged.
bool Exists(const Source& source);

}
