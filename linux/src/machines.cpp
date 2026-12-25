#include "machines.h"

#include <QSettings>
#include <algorithm>
#include <mutex>

namespace deskcam {

namespace {
const QString kList = QStringLiteral("AllowedMachines"), kId = QStringLiteral("StableID"), kUser = QStringLiteral("UserID"),
              kName = QStringLiteral("Name");
constexpr size_t kMaxName = 1000;

std::mutex changing; // Reading and writing the whole list is one step.
}

std::vector<Machine> Machines::All() const
{
    QSettings settings(QStringLiteral("DeskCam"), settings_);
    std::vector<Machine> all;
    const auto text = [&](const QString& key) { return settings.value(key).toString().toStdString(); };
    for (int i = 0, count = settings.beginReadArray(kList); i < count; ++i) {
        settings.setArrayIndex(i);
        Machine machine{ text(kId), text(kUser), text(kName) };
        if (!machine.id.empty() && !machine.userId.empty()) all.push_back(std::move(machine));
    }
    return all;
}

void Machines::Write(const std::vector<Machine>& all) const
{
    QSettings settings(QStringLiteral("DeskCam"), settings_);
    settings.remove(kList);
    if (!all.empty()) settings.beginWriteArray(kList, int(all.size()));
    for (size_t i = 0; i < all.size(); ++i) {
        settings.setArrayIndex(int(i));
        settings.setValue(kId, QString::fromStdString(all[i].id));
        settings.setValue(kUser, QString::fromStdString(all[i].userId));
        settings.setValue(kName, QString::fromStdString(all[i].name.substr(0, kMaxName)));
    }
    if (!all.empty()) settings.endArray();
    settings.sync(); // Kept also when DeskCam does not end by Quit.
}

bool Machines::Has(const std::string& id, const std::string& userId) const
{
    const auto all = All();
    return std::any_of(all.begin(), all.end(), [&](const Machine& m) { return m.id == id && m.userId == userId; });
}

void Machines::Add(const Machine& machine) const
{
    const std::lock_guard hold(changing);
    auto all = All();
    std::erase_if(all, [&](const Machine& m) { return m.id == machine.id; });
    all.push_back(machine);
    Write(all);
}

void Machines::Remove(const std::string& id) const
{
    const std::lock_guard hold(changing);
    auto all = All();
    if (std::erase_if(all, [&](const Machine& m) { return m.id == id; })) Write(all);
}

}
