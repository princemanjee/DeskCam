// The machines whose picture this user has allowed, kept in the registry of the user.
#pragma once
#include <string>
#include <vector>

namespace deskcam {

struct Machine {
    std::string id;     // Tailscale's Node.StableID
    std::string userId; // Self.UserID when it was allowed; the entry counts only for that user.
    std::string name;   // Only for showing.
};

class Machines {
public:
    // `settingsKey` is under HKEY_CURRENT_USER.
    explicit Machines(const std::wstring& settingsKey) : key_(settingsKey + L"\\Machines") {}

    std::vector<Machine> All() const;
    bool Has(const std::string& id, const std::string& userId) const;
    bool Add(const Machine& machine) const;
    void Remove(const std::string& id) const;

private:
    const std::wstring key_;
};

}
