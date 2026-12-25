// Asks the tailscale command of this computer.
#pragma once
#include "core/identity.h"

#include <QString>
#include <QStringList>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace deskcam {

// Where Tailscale's package puts it. Never looked for in PATH.
inline constexpr char kTailscalePath[] = "/usr/bin/tailscale";

// What `tailscale <arguments>` printed, or nothing when it failed or gave no answer in 5 seconds.
// Setting `cancel` ends the wait. From any thread.
using Tailscale = std::function<std::optional<std::string>(const QStringList& arguments, const std::atomic<bool>& cancel)>;

// Runs this program, by its full path and without a shell.
Tailscale TailscaleCommand(const QString& program);

// The same, read as JSON. Missing when there is no answer or it is not JSON.
Json AskTailscale(const Tailscale& tailscale, const QStringList& arguments, const std::atomic<bool>& cancel);

// Who is at the other end of a connection, and how the traffic gets there.
struct Checked {
    Identity who;
    Link link = Link::Unknown;
};
// `address` and `port` are the other end's, as the socket gives them. Takes up to 10 seconds.
Checked CheckOtherEnd(const Tailscale& tailscale, const std::string& address, uint16_t port, const std::atomic<bool>& cancel) noexcept;

// Text that came from elsewhere, fit for one line of a menu or a question.
QString ShownName(const std::string& utf8);

}
