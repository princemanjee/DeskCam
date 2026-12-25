// Who is at the other end of a connection? docs/protocol.md, section 3, on the answers of the
// tailscale command. Whatever is missing or not understood is a refusal.
#pragma once
#include "core/json.h"

#include <string>
#include <vector>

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

// A machine to send to.
struct Peer {
    std::string id;      // Tailscale's StableID
    std::string name;    // Only for showing.
    std::string address; // In Tailscale's own range.
    bool online = false;
};

struct Peers {
    std::string refusal; // "tailscale-off" or "self-tagged"; then there are none.
    std::vector<Peer> machines;
};

// The owner's other Windows, Mac and Linux computers, by name.
Peers OwnMachines(const Json& status);

}
