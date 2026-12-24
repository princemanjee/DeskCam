#include "app/machines.h"

#include <unknwn.h>
#include <winrt/base.h>

#include <windows.h>

#include <algorithm>

namespace deskcam {

// One value for each machine: its name is the id, its text "<user id> <name>".

std::vector<Machine> Machines::All() const
{
    std::vector<Machine> all;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key_.c_str(), 0, KEY_QUERY_VALUE, &key)) return all;
    std::vector<wchar_t> id(16384), text(4096);
    for (DWORD i = 0;; ++i) {
        DWORD idLength = DWORD(id.size()), type = 0, bytes = DWORD((text.size() - 1) * sizeof(wchar_t));
        const LSTATUS status = RegEnumValueW(key, i, id.data(), &idLength, nullptr, &type, reinterpret_cast<BYTE*>(text.data()), &bytes);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status == ERROR_MORE_DATA) continue; // Not one of ours.
        if (status) break;
        text[bytes / sizeof(wchar_t)] = 0; // The registry does not promise an end.
        const std::string whole = winrt::to_string(text.data());
        const auto space = whole.find(' ');
        if (type == REG_SZ && idLength && space != whole.npos)
            all.push_back({ winrt::to_string({ id.data(), idLength }), whole.substr(0, space), whole.substr(space + 1) });
    }
    RegCloseKey(key);
    return all;
}

bool Machines::Has(const std::string& id, const std::string& userId) const
{
    const auto all = All();
    return std::any_of(all.begin(), all.end(), [&](const Machine& m) { return m.id == id && m.userId == userId; });
}

bool Machines::Add(const Machine& m) const
{
    const auto text = winrt::to_hstring(m.userId + " " + m.name.substr(0, 1000));
    return !RegSetKeyValueW(HKEY_CURRENT_USER, key_.c_str(), winrt::to_hstring(m.id).c_str(), REG_SZ,
        text.c_str(), DWORD((text.size() + 1) * sizeof(wchar_t)));
}

void Machines::Remove(const std::string& id) const
{
    RegDeleteKeyValueW(HKEY_CURRENT_USER, key_.c_str(), winrt::to_hstring(id).c_str());
}

}
