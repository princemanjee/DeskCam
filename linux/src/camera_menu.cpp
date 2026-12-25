#include "camera_menu.h"

namespace deskcam {

CameraMenu::CameraMenu(const CameraSource& source) : source_(source)
{
    connect(&source_, &CameraSource::changed, this, &CameraMenu::Fill);
    Fill();
}

void CameraMenu::AddTo(QMenu& menu)
{
    menus_ << menu.addMenu(QStringLiteral("Choose camera"));
    menus_.last()->addActions(items_->actions());
}

void CameraMenu::Fill()
{
    // Later, because one of them can be what was clicked.
    if (items_) items_->deleteLater();
    for (const auto& menu : menus_)
        if (menu) menu->clear(); // The items belong to the group.
    items_ = new QActionGroup(this);
    for (const auto& camera : source_.List()) {
        QString text = camera.name;
        text.replace(QLatin1Char('&'), QStringLiteral("&&")); // One alone would underline what follows.
        auto* const item = new QAction(text, items_);
        item->setCheckable(true);
        item->setChecked(source_.Chosen() && source_.Chosen()->serial == camera.serial);
        connect(item, &QAction::triggered, this, [this, serial = camera.serial] { emit chosen(serial); });
    }
    if (source_.List().isEmpty()) (new QAction(QStringLiteral("No camera found"), items_))->setEnabled(false);
    for (const auto& menu : menus_)
        if (menu) menu->addActions(items_->actions());
}

}
