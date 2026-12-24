// Who is at the other end of a connection? docs/protocol.md, section 3, on the answers of the
// tailscale command. Whatever is missing or not understood is a refusal.
#pragma once
#include "core/json.h"

#include <string>

namespace deskcam {

struct Identity {
    std::string refusal; // A name from the table in section 3. Empty: the machine may talk to us.
    std::string id;      // Node.StableID
    std::string name;    // Node.ComputedName, only for showing.
    std::string userId;  // Self.UserID
    explicit operator bool() const { return refusal.empty(); }
};

// `address` is the other end's, as the socket gives it, without the port. `whois` is Missing when it failed.
Identity Identify(const std::string& address, const Json& status, const Json& whois);

// The first IPv4 address of this machine in Tailscale's own range. Empty when there is none or
// Tailscale is not running.
std::string OwnAddress(const Json& status);
bool IsTailscaleAddress(const std::string& ipv4);

// Unknown when `status` does not have the machine, or has no path to it now.
enum class Link { Unknown, Direct, Relayed };
Link LinkTo(const std::string& id, const Json& status);

}
