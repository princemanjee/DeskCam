#include "menu.h"

#include "core/about.h"
#include "screen_source.h"
#include "x11_screen.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>
#include <libyuv/convert_argb.h>

static void LoadResources() { Q_INIT_RESOURCE(deskcam); } // Not possible inside of a namespace.

namespace deskcam {

namespace {
constexpr Size k720p{ 1280, 720 }, k1080p{ 1920, 1080 };
const QString kHeight = QStringLiteral("Height");
const QString kHideTitleBar = QStringLiteral("HideTitleBar");
const QString kChooseText = QStringLiteral("Choose window or monitor...");

QString Words(Size size) { return QStringLiteral("%1 x %2").arg(size.width).arg(size.height); }

std::unique_ptr<Screen> ScreenOfThisDesktop()
{
    if (OnX11()) return std::make_unique<X11Screen>();
    // On a connection of its own. The portal takes the name of an app only before anything else is asked, and Qt has
    // asked on its own one already. The dialog would then say "An app wants to share your screen".
    return std::make_unique<ScreenSource>(QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("DeskCam")));
}

QIcon Icon() { return QIcon(QStringLiteral(":/deskcam.ico")); }
QIcon SendingIcon() { return QIcon(QStringLiteral(":/sending.ico")); } // The same with an arrow.

// The picture as call apps get it, on black.
class PreviewPicture : public QWidget {
public:
    PreviewPicture()
    {
        setMinimumSize(320, 180);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setAccessibleName(QStringLiteral("Preview"));
    }
    QSize sizeHint() const override { return { 640, 360 }; }

    void Show(std::shared_ptr<const Finished> finished)
    {
        if (finished == shown_) return;
        shown_ = std::move(finished);
        if (shown_) {
            const int width = int(shown_->size.width), height = int(shown_->size.height);
            if (image_.size() != QSize(width, height)) image_ = QImage(width, height, QImage::Format_RGB32);
            const uint8_t* const y = shown_->i420.data();
            const uint8_t* const u = y + size_t(width) * height;
            const uint8_t* const v = u + size_t(width) * height / 4;
            libyuv::H420ToARGB(y, width, u, width / 2, v, width / 2, image_.bits(), int(image_.bytesPerLine()), width, height);
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        if (!shown_) return;
        QRect place(QPoint(), image_.size().scaled(size(), Qt::KeepAspectRatio));
        place.moveCenter(rect().center());
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(place, image_);
    }

private:
    std::shared_ptr<const Finished> shown_;
    QImage image_;
};
}

class Window : public QWidget {
public:
    Window(QMenu* menu, std::function<void()> choose, std::function<void()> closed) : closed_(std::move(closed))
    {
        setWindowTitle(QStringLiteral("DeskCam"));
        setWindowIcon(Icon());
        line_ = new QLabel;
        line_->setTextFormat(Qt::PlainText);
        line_->setWordWrap(true);
        line_->setTextInteractionFlags(Qt::TextSelectableByMouse); // It can have a command to copy.
        picture_ = new PreviewPicture;
        auto* const chooseButton = new QPushButton(kChooseText);
        connect(chooseButton, &QPushButton::clicked, this, [choose = std::move(choose)] { choose(); });
        auto* const menuButton = new QPushButton(QStringLiteral("Menu"));
        menuButton->setMenu(menu);
        auto* const buttons = new QHBoxLayout;
        buttons->addWidget(chooseButton);
        buttons->addStretch();
        buttons->addWidget(menuButton);
        auto* const all = new QVBoxLayout(this);
        all->addWidget(line_);
        all->addWidget(picture_, 1);
        all->addLayout(buttons);

        // The newest picture only, so nothing queues when drawing is slow.
        timer_.setTimerType(Qt::PreciseTimer);
        timer_.setInterval(1000 / 30);
        connect(&timer_, &QTimer::timeout, this, [this] { picture_->Show(engine_->Preview()); });
    }

    // With nothing before the engine is gone.
    void Connect(Engine* engine)
    {
        engine_ = engine;
        timer_.stop();
        Look();
    }

    void Say(const QString& text) { line_->setText(text); }

    // Whether the user can see it, as far as the desktop tells.
    bool IsShown() const { return isVisible() && !isMinimized() && windowHandle() && windowHandle()->isExposed(); }

protected:
    void closeEvent(QCloseEvent* event) override
    {
        event->accept();
        closed_();
    }
    void showEvent(QShowEvent*) override
    {
        windowHandle()->installEventFilter(this);
        Look();
    }
    void hideEvent(QHideEvent*) override { Look(); }
    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::WindowStateChange) Look();
        QWidget::changeEvent(event);
    }
    bool eventFilter(QObject*, QEvent* event) override
    {
        // On Wayland nobody says that a window is minimised, but that it need not be drawn.
        if (event->type() == QEvent::Expose) Look();
        return false;
    }

private:
    void Look()
    {
        if (!engine_) return;
        const bool shown = IsShown();
        engine_->SetWindowShown(shown);
        if (shown == timer_.isActive()) return;
        shown ? timer_.start() : timer_.stop();
    }

    const std::function<void()> closed_;
    Engine* engine_ = nullptr;
    QLabel* line_;
    PreviewPicture* picture_;
    QTimer timer_;
};

App::App(const Instance& instance, Engine::OpenCamera open)
    : settings_(QStringLiteral("DeskCam"), QLatin1String(instance.settings)),
      size_(settings_.value(kHeight).toUInt() == k1080p.height ? k1080p : k720p),
      screen_(ScreenOfThisDesktop()), source_(*screen_), installed_(size_)
{
    LoadResources();
    const auto own = [this] {
        const auto camera = installed_.Newest();
        return camera ? camera : source_.Newest();
    };
    engine_ = std::make_unique<Engine>(std::move(open), own, size_, [this] {
        QMetaObject::invokeMethod(this, [this] { Follow(); }, Qt::QueuedConnection);
    });
    receiving_ = std::make_unique<Receiving>(instance, *engine_);
    sending_ = std::make_unique<Sending>(instance, own);

    const auto item = [this](const QString& text, auto what) {
        auto* const action = new QAction(text, this);
        connect(action, &QAction::triggered, this, what);
        return action;
    };
    for (int i = 0; i < 8; ++i) { // Two for Receive, two for Send, and what is wrong with the camera.
        lines_ << new QAction(this);
        lines_.last()->setEnabled(false);
    }
    choose_ = item(kChooseText, &App::Choose);
    preview_ = item(QStringLiteral("Show preview"), [this] { Show({}); });
    toggle_ = item(QStringLiteral("Stop camera"), &App::ToggleCamera);
    sizes_ = new QActionGroup(this);
    for (const Size size : { k720p, k1080p }) {
        auto* const action = item(Words(size), [this, size] { SetSize(size); });
        action->setCheckable(true);
        action->setChecked(size == size_);
        sizes_->addAction(action);
    }
    hideBar_ = item(QStringLiteral("Hide title bar"), [this] {
        source_.SetHideTitleBar(hideBar_->isChecked());
        settings_.setValue(kHideTitleBar, hideBar_->isChecked());
        settings_.sync();
    });
    if (OnX11()) {
        hideBar_->setCheckable(true);
        hideBar_->setChecked(settings_.value(kHideTitleBar, true).toBool());
        source_.SetHideTitleBar(hideBar_->isChecked());
    } else {
        hideBar_->setText(QStringLiteral("Hide title bar (not possible on Wayland)"));
        hideBar_->setEnabled(false);
        hideBar_->setVisible(QGuiApplication::platformName() != QStringLiteral("offscreen"));
    }
    about_ = item(QStringLiteral("About DeskCam"), &App::ShowAbout);
    quit_ = item(QStringLiteral("Quit"), &App::Quit);
    trayMenu_ = std::make_unique<QMenu>();
    buttonMenu_ = std::make_unique<QMenu>();
    Fill(*trayMenu_);
    Fill(*buttonMenu_);

    window_ = std::make_unique<Window>(buttonMenu_.get(), [this] { Choose(); }, [this] {
        if (!QSystemTrayIcon::isSystemTrayAvailable()) Quit(); // Else nobody could open it again.
    });
    window_->Connect(engine_.get());
    tray_ = std::make_unique<QSystemTrayIcon>(Icon());
    tray_->setContextMenu(trayMenu_.get());
    connect(tray_.get(), &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason how) {
        if (how == QSystemTrayIcon::Trigger || how == QSystemTrayIcon::DoubleClick) Show({});
    });

    connect(&cameras_, &CameraMenu::chosen, this, &App::ChooseCamera);
    connect(&installed_, &CameraSource::changed, this, &App::Follow);
    connect(&installed_, &CameraSource::failed, this,
            [this](const QString& why) { Notify(QStringLiteral("No picture from the camera"), why); });
    connect(&installed_, &CameraSource::unplugged, this,
            [this](const QString& why) { SourceEnded(QStringLiteral("The source is gone"), why); });
    connect(&source_, &Screen::shown, this, [this] {
        installed_.Stop();
        sourceProblem_.clear();
        if (!engine_->Now().camera) engine_->StartCamera(); // As on Windows: who picks something wants it seen.
        if (!sending_->IsOn()) receiving_->SwitchOff();     // The same. While DeskCam sends, it is for the other machine.
        Follow();
    });
    connect(&source_, &Screen::failed, this,
            [this](const QString& why) { SourceEnded(QStringLiteral("The source was not changed"), why); });
    connect(&source_, &Screen::ended, this,
            [this](const QString& why) { SourceEnded(QStringLiteral("The source is gone"), why); });

    connect(receiving_.get(), &Receiving::switched, this, [this](bool on) {
        if (on && !engine_->Now().camera) engine_->StartCamera();
        Follow();
    });
    connect(receiving_.get(), &Receiving::changed, this, &App::Follow);
    connect(receiving_.get(), &Receiving::asks, this, [this](const QString& name) {
        // The desktop decides whether the question itself comes to the front.
        Notify(QStringLiteral("A machine asks to send its picture"),
               QStringLiteral("Allow or refuse %1 in the window of DeskCam.").arg(name));
    });
    connect(receiving_.get(), &Receiving::ended, this, [this](const QString& why) {
        Notify(QStringLiteral("The picture ended"), QStringLiteral("The camera shows black. ") + why);
    });
    connect(sending_.get(), &Sending::changed, this, &App::Follow);
    connect(sending_.get(), &Sending::stopped, this, [this](const QString& why) { Notify(QStringLiteral("Sending has stopped"), why); });

    // From the start, black until something is picked, so that a call app has it in its list already.
    engine_->StartCamera();
    Follow();
    tray_->show();
    window_->show();
}

App::~App()
{
    window_->Connect(nullptr);
}

QWidget& App::ItsWindow() { return *window_; }

void App::Fill(QMenu& menu)
{
    menu.addActions(lines_);
    menu.addSeparator();
    menu.addAction(choose_);
    cameras_.AddTo(menu);
    menu.addActions({ preview_, toggle_ });
    menu.addMenu(QStringLiteral("Resolution"))->addActions(sizes_->actions());
    menu.addAction(hideBar_);
    menu.addSeparator();
    sending_->AddTo(menu);
    receiving_->AddTo(menu);
    menu.addSeparator();
    menu.addActions({ about_, quit_ });
}

void App::Show(const QString& activation)
{
    if (!activation.isEmpty()) qputenv("XDG_ACTIVATION_TOKEN", activation.toUtf8()); // Where Qt looks for it.
    if (window_->isMinimized()) window_->showNormal();
    window_->show();
    window_->raise();
    window_->activateWindow();
}

void App::Choose()
{
    sourceProblem_.clear();
    Follow();
    source_.Choose();
}

// It is known at once what is shown, so unlike with a window nothing has to come first. The picture of before stays until
// the camera has one.
void App::ChooseCamera(quint64 serial)
{
    if (!engine_) return;
    sourceProblem_.clear();
    installed_.Choose(serial, source_.Newest());
    source_.Stop();
    if (!engine_->Now().camera) engine_->StartCamera();
    if (!sending_->IsOn()) receiving_->SwitchOff();
    Show({}); // As on the Mac: whoever chooses a camera sees it.
}

void App::ToggleCamera()
{
    if (engine_->Now().camera) return engine_->StopCamera();
    engine_->StartCamera();
    installed_.Retry();
}

void App::SetSize(Size size)
{
    size_ = size;
    settings_.setValue(kHeight, size.height);
    settings_.sync(); // Kept also when DeskCam does not end by Quit.
    engine_->SetSize(size);
}

void App::ShowAbout()
{
    if (!aboutDialog_) {
        aboutDialog_ = new QDialog;
        aboutDialog_->setAttribute(Qt::WA_DeleteOnClose);
        aboutDialog_->setWindowTitle(QStringLiteral("About DeskCam"));
        aboutDialog_->setWindowIcon(Icon());
        auto* const icon = new QLabel;
        icon->setPixmap(Icon().pixmap(48));
        auto* const name = new QLabel(QStringLiteral("DeskCam"));
        QFont large = name->font();
        large.setPointSizeF(large.pointSizeF() * 5 / 3);
        large.setWeight(QFont::DemiBold);
        name->setFont(large);
        auto* const text = new QLabel(QString::fromUtf8(kAboutText));
        text->setTextFormat(Qt::PlainText);
        text->setWordWrap(true);
        text->setMinimumWidth(372);
        auto* const link = new QLabel(QStringLiteral("<a href=\"%1\">Open the DeskCam page</a>").arg(QLatin1String(kAboutPage)));
        link->setOpenExternalLinks(true);
        link->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
        auto* const close = new QDialogButtonBox(QDialogButtonBox::Close);
        connect(close, &QDialogButtonBox::rejected, aboutDialog_, &QDialog::close);

        auto* const beside = new QVBoxLayout;
        beside->addWidget(name);
        beside->addWidget(new QLabel(QStringLiteral("Version " DESKCAM_VERSION)));
        auto* const top = new QHBoxLayout;
        top->addWidget(icon);
        top->addSpacing(8);
        top->addLayout(beside, 1);
        auto* const all = new QVBoxLayout(aboutDialog_);
        all->setContentsMargins(24, 24, 24, 16);
        all->setSpacing(16);
        all->addLayout(top);
        all->addWidget(text);
        all->addWidget(link);
        all->addWidget(close);
    }
    aboutDialog_->show();
    aboutDialog_->raise();
    aboutDialog_->activateWindow();
}

void App::Quit()
{
    if (!engine_) return;
    delete aboutDialog_;
    window_->Connect(nullptr);
    sending_->SwitchOff();
    receiving_->SwitchOff();
    engine_ = nullptr; // Black, and no camera.
    installed_.Stop();
    source_.Stop(); // Nothing is shared any more.
    window_->hide();
    tray_->hide();
    emit quit();
}

QStringList App::Lines() const
{
    const auto kind = source_.Now();
    const QString showing = QStringLiteral("Showing ");
    const QString own = !sourceProblem_.isEmpty() ? sourceProblem_
        : installed_.Chosen()                     ? installed_.Line()
        : kind == Screen::Kind::Window            ? showing + QStringLiteral("a window")
        : kind == Screen::Kind::Monitor           ? showing + QStringLiteral("a monitor")
                                                  : QString();
    QStringList lines = receiving_->IsOn() ? receiving_->Lines()
        : QStringList{ own.isEmpty() ? QStringLiteral("No source. Choose a window or monitor.") : own };
    if (const QString line = sending_->Line(); !line.isEmpty()) lines << line;
    if (sending_->IsOn() && receiving_->IsOn()) // The source is not the first line then.
        lines << QStringLiteral("It gets: ") + (own.isEmpty() ? QStringLiteral("black, no source")
            : own.startsWith(showing)                         ? own.mid(showing.size())
                                                              : QStringLiteral("black. ") + own);
    const auto state = engine_->Now();
    if (!state.problem.empty()) {
        static const QRegularExpression sentence(QStringLiteral("(?<=\\.) "));
        lines << QString::fromStdString(state.problem).split(sentence);
    } else if (!state.camera) {
        lines << QStringLiteral("The camera is stopped.");
    } else if (state.waits) {
        lines << QStringLiteral("The camera changes to %1 when the app stops using it.").arg(Words(size_));
    }
    return lines;
}

void App::Follow()
{
    if (!engine_) return;
    const auto state = engine_->Now();
    receiving_->Follow(state);
    // The source rests while another machine's picture is shown here, but not while another machine shows the source.
    const auto wanted = sending_->Wanted();
    const bool shown = state.needed && !receiving_->IsOn(), needed = shown || wanted;
    sending_->SetSourceOn(needed); // First: what the source has now is an old picture.
    source_.SetNeeded(needed);
    installed_.SetSize(wanted && (!shown || wanted->height > state.size.height) ? *wanted : state.size);
    installed_.SetNeeded(needed);
    const QStringList lines = Lines();
    for (qsizetype i = 0; i < lines_.size(); ++i) {
        lines_[i]->setText(lines.value(i));
        lines_[i]->setVisible(i < lines.size());
    }
    toggle_->setText(state.camera ? QStringLiteral("Stop camera") : QStringLiteral("Start camera"));
    window_->Say(lines.join(QLatin1Char('\n')));
    const bool sending = sending_->IsOn();
    tray_->setToolTip(QStringLiteral("DeskCam: ") + lines.first() + (sending ? QLatin1Char('\n') + sending_->Line() : QString()));
    if (std::exchange(arrow_, sending) != sending) {
        const QIcon icon = sending ? SendingIcon() : Icon();
        tray_->setIcon(icon);
        window_->setWindowIcon(icon);
    }

    const QString before = std::exchange(cameraProblem_, QString::fromStdString(state.problem));
    if (!cameraProblem_.isEmpty() && cameraProblem_ != before && !window_->IsShown())
        Notify(QStringLiteral("No DeskCam camera"), cameraProblem_);
}

void App::SourceEnded(const QString& title, const QString& why)
{
    sourceProblem_ = why;
    Follow();
    // The camera shows another picture then, and this is said when that is over.
    if (!receiving_->IsOn() || sending_->IsOn() || source_.Now() != Screen::Kind::Nothing || installed_.Chosen()) Notify(title, why);
}

// Not by the tray icon, because there may be none.
void App::Notify(const QString& title, const QString& text)
{
    auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("/org/freedesktop/Notifications"),
                                                  QStringLiteral("org.freedesktop.Notifications"), QStringLiteral("Notify"));
    const QVariantMap hints{ { QStringLiteral("desktop-entry"), QLatin1String(kAppId) } };
    // The desktop reads the text as markup, and it can have the name of another machine.
    message << QStringLiteral("DeskCam") << 0u << QLatin1String(kAppId) << title << text.toHtmlEscaped() << QStringList() << hints << -1;
    QDBusConnection::sessionBus().asyncCall(message);
}

}
