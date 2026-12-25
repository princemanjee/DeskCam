// DeskCam as the user sees it: the tray icon, its menu, the window and About, and what they do.
#pragma once
#include "camera_menu.h"
#include "engine.h"
#include "instance.h"
#include "receiving.h"
#include "screen.h"
#include "sending.h"

#include <QActionGroup>
#include <QMenu>
#include <QPointer>
#include <QSettings>
#include <QSystemTrayIcon>
#include <memory>

class QDialog;

namespace deskcam {

class Window;

// For Qt's main thread.
class App : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.princemanjee.deskcam")

public:
    // Offers the camera, puts the icon into the tray and opens the window.
    App(const Instance& instance, Engine::OpenCamera open);
    ~App() override;

    QMenu& Menu() { return *trayMenu_; }
    QWidget& ItsWindow();

public slots:
    // Opens the window, or brings it to the front. A second start of DeskCam calls it, with what the desktop gave it
    // for that (XDG_ACTIVATION_TOKEN), or nothing.
    Q_SCRIPTABLE void Show(const QString& activation);

signals:
    void quit(); // The camera is gone and the program can end.

private:
    void Fill(QMenu& menu);
    void Choose();
    void ChooseCamera(quint64 serial);
    void ToggleCamera();
    void SetSize(Size size);
    void ShowAbout();
    void Quit();
    void Follow(); // Shows what is the case now.
    void SourceEnded(const QString& title, const QString& why);
    void Notify(const QString& title, const QString& text);
    QStringList Lines() const;

    QSettings settings_;
    Size size_;
    QString sourceProblem_, cameraProblem_;
    const std::unique_ptr<Screen> screen_; // The one for this desktop,
    Screen& source_;                       // which is only called by this name.
    CameraSource installed_;               // Never both: who picks one ends the other.
    std::unique_ptr<Engine> engine_; // After the sources, which it asks.
    std::unique_ptr<Receiving> receiving_; // After the engine, which gets its pictures.
    std::unique_ptr<Sending> sending_;     // After the sources, which it asks.
    bool arrow_ = false;                   // In the icon, while DeskCam sends.

    QList<QAction*> lines_; // The grey ones at the top.
    QAction *choose_, *preview_, *toggle_, *hideBar_, *about_, *quit_;
    QActionGroup* sizes_;
    CameraMenu cameras_{ installed_ };
    // The same items in both, but Qt gives one menu either to the tray or to a button.
    std::unique_ptr<QMenu> trayMenu_, buttonMenu_;
    std::unique_ptr<Window> window_;
    std::unique_ptr<QSystemTrayIcon> tray_;
    QPointer<QDialog> aboutDialog_;
};

}
