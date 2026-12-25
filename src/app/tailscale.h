// Asks the tailscale command of this machine.
#pragma once
#include <windows.h>

#include "core/identity.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace deskcam {

// What `tailscale <arguments>` printed, or nothing when it failed or gave no answer in 5 seconds.
// Setting `cancel` ends the wait.
using Tailscale = std::function<std::optional<std::string>(const std::wstring& arguments, HANDLE cancel)>;

// Runs this program, by its full path, without a shell or a window.
Tailscale TailscaleCommand(std::wstring program);

// The same, read as JSON. Missing when there is no answer or it is not JSON.
Json AskTailscale(const Tailscale& tailscale, const std::wstring& arguments, HANDLE cancel);

// Who is at the other end of a connection, and how the traffic gets there.
struct Checked {
    Identity who;
    Link link = Link::Unknown;
};
// `address` and `port` are the other end's, as the socket gives them. Takes up to 10 seconds.
Checked CheckOtherEnd(const Tailscale& tailscale, const std::string& address, uint16_t port, HANDLE cancel) noexcept;

// Text that came from elsewhere, fit for one line of a menu or a question.
std::wstring ShownName(const std::string& utf8);

// Where the Tailscale setup puts it.
std::wstring TailscalePath();

// The folder of the running program, with a backslash at the end.
std::wstring ProgramFolder();

}
