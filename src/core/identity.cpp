#include "core/identity.h"

#include <algorithm>
#include <cstdio>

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
}

Identity Identify(const std::string& address, const Json& status, const Json& whois)
{
    const Json& me = status["Self"];
    if (!IsRunning(status) || !IsText(me["ID"]) || !IsId(me["UserID"])) return Refuse("tailscale-off");
    if (!IsEmptyList(me["Tags"])) return Refuse("self-tagged");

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
    unsigned a, b, c, d;
    char more;
    if (sscanf_s(ipv4.c_str(), "%3u.%3u.%3u.%3u%c", &a, &b, &c, &d, &more, 1u) != 4) return false;
    return a == 100 && b >= 64 && b < 128 && c < 256 && d < 256;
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

}
