#include "core/identity.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <system_error>
#include <tuple>

namespace deskcam {

namespace {
using Kind = Json::Kind;

bool IsText(const Json& j) { return j.kind == Kind::Text && !j.text.empty(); }

bool IsId(const Json& j)
{
    return j.kind == Kind::Number && j.text[0] >= '1' && j.text[0] <= '9'
        && std::all_of(j.text.begin(), j.text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool IsEmptyList(const Json& j)
{
    return j.kind == Kind::Missing || j.kind == Kind::Null || (j.kind == Kind::List && j.items.empty());
}

bool IsRunning(const Json& status)
{
    return status["BackendState"].kind == Kind::Text && status["BackendState"].text == "Running";
}

Identity Refuse(const char* why)
{
    Identity i;
    i.refusal = why;
    return i;
}

// Why this machine has no user to compare with, or null.
const char* RefusalOfSelf(const Json& status)
{
    const Json& me = status["Self"];
    if (!IsRunning(status) || !IsText(me["ID"]) || !IsId(me["UserID"])) return "tailscale-off";
    return IsEmptyList(me["Tags"]) ? nullptr : "self-tagged";
}
}

Identity Identify(const std::string& address, const Json& status, const Json& whois)
{
    const Json& me = status["Self"];
    if (const char* why = RefusalOfSelf(status)) return Refuse(why);

    const Json& node = whois["Node"];
    const Json& profile = whois["UserProfile"]["ID"];
    if (!IsText(node["StableID"]) || !IsId(node["User"]) || !IsId(profile)) return Refuse("unknown");
    const auto& addresses = node["Addresses"].items;
    if (std::none_of(addresses.begin(), addresses.end(),
            [&](const Json& a) { return a.kind == Kind::Text && a.text == address + "/32"; }))
        return Refuse("unknown");
    if (node["StableID"].text == me["ID"].text) return Refuse("this-machine");
    if (!IsEmptyList(node["Tags"])) return Refuse("tagged");
    const Json& sharer = node["Sharer"];
    if (sharer.kind != Kind::Missing && !(sharer.kind == Kind::Number && sharer.text == "0")) return Refuse("shared");
    if (node["User"].text != me["UserID"].text || profile.text != me["UserID"].text) return Refuse("other-user");

    const Json& name = node["ComputedName"];
    return { "", node["StableID"].text, name.kind == Kind::Text ? name.text : "", me["UserID"].text };
}

bool IsTailscaleAddress(const std::string& ipv4)
{
    unsigned part[4];
    const char* at = ipv4.data();
    const char* const end = at + ipv4.size();
    for (int i = 0; i < 4; ++i) {
        if (i && (at == end || *at++ != '.')) return false;
        const auto [next, error] = std::from_chars(at, end - at > 3 ? at + 3 : end, part[i]);
        if (error != std::errc()) return false;
        at = next;
    }
    return at == end && part[0] == 100 && part[1] >= 64 && part[1] < 128 && part[2] < 256 && part[3] < 256;
}

std::string OwnAddress(const Json& status)
{
    if (!IsRunning(status)) return "";
    for (const Json& a : status["Self"]["TailscaleIPs"].items)
        if (a.kind == Kind::Text && IsTailscaleAddress(a.text)) return a.text;
    return "";
}

Link LinkTo(const std::string& id, const Json& status)
{
    for (const auto& [key, peer] : status["Peer"].fields) {
        if (peer["ID"].kind != Kind::Text || peer["ID"].text != id) continue;
        if (IsText(peer["CurAddr"])) return Link::Direct;
        return IsText(peer["Relay"]) || IsText(peer["PeerRelay"]) ? Link::Relayed : Link::Unknown;
    }
    return Link::Unknown;
}

Peers OwnMachines(const Json& status)
{
    Peers found;
    if (const char* why = RefusalOfSelf(status)) {
        found.refusal = why;
        return found;
    }
    const Json& me = status["Self"];
    for (const auto& [key, peer] : status["Peer"].fields) {
        const Json& os = peer["OS"];
        const Json& sharee = peer["ShareeNode"];
        const bool shared = sharee.kind != Kind::Missing && sharee.kind != Kind::Null
            && !(sharee.kind == Kind::Bool && sharee.text == "false");
        if (!IsId(peer["UserID"]) || peer["UserID"].text != me["UserID"].text) continue;
        if (!IsText(peer["ID"]) || peer["ID"].text == me["ID"].text) continue;
        if (!IsEmptyList(peer["Tags"]) || shared) continue;
        if (os.kind != Kind::Text || (os.text != "windows" && os.text != "macOS" && os.text != "linux")) continue;

        Peer p;
        p.id = peer["ID"].text;
        for (const Json& a : peer["TailscaleIPs"].items)
            if (p.address.empty() && a.kind == Kind::Text && IsTailscaleAddress(a.text)) p.address = a.text;
        if (p.address.empty()) continue;
        if (IsText(peer["DNSName"])) p.name = peer["DNSName"].text.substr(0, peer["DNSName"].text.find('.'));
        if (p.name.empty()) p.name = IsText(peer["HostName"]) ? peer["HostName"].text : p.address;
        p.online = peer["Online"].kind == Kind::Bool && peer["Online"].text == "true";
        found.machines.push_back(std::move(p));
    }
    std::sort(found.machines.begin(), found.machines.end(),
        [](const Peer& a, const Peer& b) { return std::tie(a.name, a.id) < std::tie(b.name, b.id); });
    return found;
}

}
