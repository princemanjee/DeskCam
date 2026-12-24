// Asks the tailscale command of this machine.
#pragma once
#include <windows.h>

#include <functional>
#include <optional>
#include <string>

namespace deskcam {

// What `tailscale <arguments>` printed, or nothing when it failed or gave no answer in 5 seconds.
// Setting `cancel` ends the wait.
using Tailscale = std::function<std::optional<std::string>(const std::wstring& arguments, HANDLE cancel)>;

// Runs this program, by its full path, without a shell or a window.
Tailscale TailscaleCommand(std::wstring program);

// Where the Tailscale setup puts it.
std::wstring TailscalePath();

// The folder of the running program, with a backslash at the end.
std::wstring ProgramFolder();

}
