// A small JSON reader. Numbers stay as the text they were written in, because Tailscale's
// user ids are 64 bit integers and a double cannot tell all of those apart.
#pragma once
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace deskcam {

struct Json {
    enum class Kind { Missing, Null, Bool, Number, Text, List, Object };

    Kind kind = Kind::Missing;
    std::string text; // Of a number, a text, or "true" and "false".
    std::vector<Json> items;
    std::map<std::string, Json, std::less<>> fields;

    // A Missing value when this is not an object or has no such field, so lookups can be chained.
    const Json& operator[](std::string_view name) const;

    // Nothing when the text is not exactly one JSON value.
    static std::optional<Json> Parse(std::string_view text);
};

}
