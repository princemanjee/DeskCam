#pragma once
#include <windows.h>

#include <optional>
#include <string>
#include <vector>

namespace deskcam {

// One monitor or one window. Exactly one of the handles is set.
struct Source {
    HMONITOR monitor = nullptr;
    HWND window = nullptr;
    std::wstring label;

    bool SameAs(const Source& o) const { return monitor == o.monitor && window == o.window; }
};

// The source that the owner chose, and a number that is another one for every choice.
struct Chosen {
    std::optional<Source> source;
    unsigned version = 0;
};

// Monitors first, then windows from front to back.
std::vector<Source> ListSources();

// False once the window is closed or the monitor is unplugged.
bool Exists(const Source& source);

}
