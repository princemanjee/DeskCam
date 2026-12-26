// How long a test waits for something that must happen. How soon it does depends on what else the computer does, so this
// only ends a test that hangs. A test that promises a speed measures it itself.
#pragma once
#include <chrono>

namespace deskcam {

inline constexpr std::chrono::seconds kBusy{ 30 };

}
