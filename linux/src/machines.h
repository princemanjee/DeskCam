// The machines whose picture this user has allowed, kept in the settings of the user.
#pragma once
#include <QString>
#include <string>
#include <vector>

namespace deskcam {

struct Machine {
    std::string id;     // Tailscale's Node.StableID
    std::string userId; // Self.UserID when it was allowed; the entry counts only for that user.
    std::string name;   // Only for showing.
};

// From any thread.
class Machines {
public:
    explicit Machines(const QString& settings) : settings_(settings) {} // The file, in ~/.config/DeskCam/.

    std::vector<Machine> All() const;
    bool Has(const std::string& id, const std::string& userId) const;
    void Add(const Machine& machine) const;
    void Remove(const std::string& id) const;

private:
    void Write(const std::vector<Machine>& all) const;

    QString settings_;
};

}
