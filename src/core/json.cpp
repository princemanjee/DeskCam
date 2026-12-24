#include "core/json.h"

#include <cstdint>

namespace deskcam {

namespace {
constexpr int kMaxDepth = 64;

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

void AppendUtf8(std::string& out, uint32_t c)
{
    if (c < 0x80) {
        out += char(c);
    } else if (c < 0x800) {
        out += char(0xC0 | c >> 6);
        out += char(0x80 | (c & 63));
    } else if (c < 0x10000) {
        out += char(0xE0 | c >> 12);
        out += char(0x80 | (c >> 6 & 63));
        out += char(0x80 | (c & 63));
    } else {
        out += char(0xF0 | c >> 18);
        out += char(0x80 | (c >> 12 & 63));
        out += char(0x80 | (c >> 6 & 63));
        out += char(0x80 | (c & 63));
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : rest_(text) {}

    bool Whole(Json& out)
    {
        if (!Value(out, 0)) return false;
        Space();
        return rest_.empty();
    }

private:
    void Space()
    {
        const auto at = rest_.find_first_not_of(" \t\r\n");
        rest_.remove_prefix(at == rest_.npos ? rest_.size() : at);
    }
    bool Take(std::string_view word)
    {
        if (!rest_.starts_with(word)) return false;
        rest_.remove_prefix(word.size());
        return true;
    }
    bool TakeAfterSpace(char c)
    {
        Space();
        return Take({ &c, 1 });
    }

    bool Value(Json& out, int depth)
    {
        if (depth > kMaxDepth) return false;
        Space();
        if (rest_.empty()) return false;
        if (rest_[0] == '{') return Object(out, depth);
        if (rest_[0] == '[') return List(out, depth);
        if (rest_[0] == '"') {
            out.kind = Json::Kind::Text;
            return Text(out.text);
        }
        if (Take("null")) {
            out.kind = Json::Kind::Null;
            return true;
        }
        for (const char* word : { "true", "false" })
            if (Take(word)) {
                out.kind = Json::Kind::Bool;
                out.text = word;
                return true;
            }
        out.kind = Json::Kind::Number;
        return Number(out.text);
    }

    bool Object(Json& out, int depth)
    {
        out.kind = Json::Kind::Object;
        Take("{");
        if (TakeAfterSpace('}')) return true;
        do {
            std::string name;
            Json value;
            Space();
            if (!Text(name) || !TakeAfterSpace(':') || !Value(value, depth + 1)) return false;
            out.fields.insert_or_assign(std::move(name), std::move(value));
        } while (TakeAfterSpace(','));
        return TakeAfterSpace('}');
    }

    bool List(Json& out, int depth)
    {
        out.kind = Json::Kind::List;
        Take("[");
        if (TakeAfterSpace(']')) return true;
        do {
            if (!Value(out.items.emplace_back(), depth + 1)) return false;
        } while (TakeAfterSpace(','));
        return TakeAfterSpace(']');
    }

    size_t Digits(size_t at) const
    {
        while (at < rest_.size() && IsDigit(rest_[at])) ++at;
        return at;
    }

    bool Number(std::string& out)
    {
        const size_t first = rest_.starts_with('-') ? 1 : 0;
        size_t end = Digits(first);
        if (end == first || (rest_[first] == '0' && end > first + 1)) return false;
        if (end < rest_.size() && rest_[end] == '.') {
            const size_t from = end + 1;
            if ((end = Digits(from)) == from) return false;
        }
        if (end < rest_.size() && (rest_[end] == 'e' || rest_[end] == 'E')) {
            size_t from = end + 1;
            if (from < rest_.size() && (rest_[from] == '+' || rest_[from] == '-')) ++from;
            if ((end = Digits(from)) == from) return false;
        }
        out = rest_.substr(0, end);
        rest_.remove_prefix(end);
        return true;
    }

    bool Hex4(uint32_t& out)
    {
        if (rest_.size() < 4) return false;
        out = 0;
        for (char c : rest_.substr(0, 4)) {
            const int v = IsDigit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (v < 0) return false;
            out = out << 4 | uint32_t(v);
        }
        rest_.remove_prefix(4);
        return true;
    }

    bool Text(std::string& out)
    {
        if (!Take("\"")) return false;
        while (!rest_.empty()) {
            const char c = rest_[0];
            rest_.remove_prefix(1);
            if (c == '"') return true;
            if (uint8_t(c) < 0x20) return false;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (rest_.empty()) return false;
            const char escape = rest_[0];
            rest_.remove_prefix(1);
            constexpr std::string_view from = "\"\\/bfnrt", to = "\"\\/\b\f\n\r\t";
            if (const auto at = from.find(escape); at != from.npos) {
                out += to[at];
                continue;
            }
            uint32_t code = 0, low = 0;
            if (escape != 'u' || !Hex4(code)) return false;
            if (code >= 0xD800 && code < 0xE000) { // Half of a character, which needs its other half.
                if (code >= 0xDC00 || !Take("\\u") || !Hex4(low) || low < 0xDC00 || low >= 0xE000) return false;
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
            }
            AppendUtf8(out, code);
        }
        return false;
    }

    std::string_view rest_;
};
}

const Json& Json::operator[](std::string_view name) const
{
    static const Json missing;
    const auto found = fields.find(name);
    return found == fields.end() ? missing : found->second;
}

std::optional<Json> Json::Parse(std::string_view text)
{
    Json value;
    if (!Parser(text).Whole(value)) return std::nullopt;
    return value;
}

}
