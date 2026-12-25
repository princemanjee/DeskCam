// "Choose camera" in the menu: the installed cameras, with a mark at the one that is the source.
#pragma once
#include "camera_source.h"

#include <QActionGroup>
#include <QMenu>
#include <QPointer>

namespace deskcam {

class CameraMenu : public QObject {
    Q_OBJECT

public:
    explicit CameraMenu(const CameraSource& source);

    // The same items are in each menu that has the submenu.
    void AddTo(QMenu& menu);

signals:
    void chosen(quint64 serial);

private:
    void Fill();

    const CameraSource& source_;
    QList<QPointer<QMenu>> menus_;
    QActionGroup* items_ = nullptr;
};

}
