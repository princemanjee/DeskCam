#include "x11_screen.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <utility>

namespace deskcam {

namespace {
constexpr int kPreviewMs = 66, kListMs = 1000;

// Qt goes to the first one when the list gets the keyboard, and the first Down would then pass over it.
class List : public QListWidget {
protected:
    void focusInEvent(QFocusEvent* event) override
    {
        const bool none = currentRow() < 0;
        QListWidget::focusInEvent(event);
        if (none) selectionModel()->setCurrentIndex({}, QItemSelectionModel::NoUpdate);
    }
};

// The source as it is, or words in its place.
class SourcePicture : public QWidget {
public:
    SourcePicture()
    {
        setFixedSize(480, 270);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setAccessibleName(QStringLiteral("Preview"));
    }
    void Show(std::shared_ptr<const Image> image, const QString& words)
    {
        if (image == image_ && words == words_) return;
        image_ = std::move(image);
        words_ = words;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        if (image_) {
            const int width = int(image_->size.width), height = int(image_->size.height);
            const QImage whole(image_->bgra.get(), width, height, width * 4, QImage::Format_RGB32);
            const QSize size = (QSizeF(this->size()) * devicePixelRatio()).toSize();
            QImage small = whole.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            small.setDevicePixelRatio(devicePixelRatio());
            QRectF place(QPointF(), small.deviceIndependentSize());
            place.moveCenter(QRectF(rect()).center());
            painter.drawImage(place.topLeft(), small);
        } else {
            painter.setPen(QColor(170, 170, 170));
            painter.drawText(rect().adjusted(24, 0, -24, 0), Qt::AlignCenter | Qt::TextWordWrap, words_);
        }
    }

private:
    std::shared_ptr<const Image> image_;
    QString words_;
};
}

class X11Picker : public QDialog {
public:
    // `chosen` gets the source with the capture that was the preview, so its picture is there at once.
    using Chosen = std::function<void(const X11Target&, std::unique_ptr<X11Capture>)>;

    X11Picker(const X11Target* current, bool hide, Chosen chosen) : chosen_(std::move(chosen)), hide_(hide)
    {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(QStringLiteral("DeskCam - choose a source"));
        setWindowIcon(QIcon(QStringLiteral(":/deskcam.ico")));
        list_ = new List;
        list_->setMinimumWidth(320);
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list_->setAccessibleName(QStringLiteral("Monitors and windows"));
        picture_ = new SourcePicture;
        auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
        use_ = buttons->addButton(QStringLiteral("Use this source"), QDialogButtonBox::AcceptRole);
        auto* const right = new QVBoxLayout;
        right->addWidget(picture_);
        right->addStretch();
        right->addWidget(buttons);
        auto* const all = new QHBoxLayout(this);
        all->addWidget(list_, 1);
        all->addLayout(right);
        // For Enter in the list. Now that they are in the dialog, or it would take Cancel.
        buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
        use_->setDefault(true);

        connect(buttons, &QDialogButtonBox::accepted, this, [this] { Use(); });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(list_, &QListWidget::itemDoubleClicked, this, [this] { Use(); });
        connect(list_, &QListWidget::itemSelectionChanged, this, [this] { Preview(); });
        connect(&pictures_, &QTimer::timeout, this, [this] { Look(); });
        connect(&lists_, &QTimer::timeout, this, [this] { Fill(Selected()); });
        Fill(current);
        Preview();
        pictures_.start(kPreviewMs);
        lists_.start(kListMs);
        list_->setFocus();
    }

    void SetHideTitleBar(bool hide)
    {
        hide_ = hide;
        if (capture_) capture_->SetHideTitleBar(hide);
    }

private:
    const X11Target* Selected() const
    {
        // What is selected, and not where the keyboard is: a screen reader changes only the first.
        const auto rows = list_->selectionModel()->selectedRows();
        return rows.isEmpty() ? nullptr : &targets_[size_t(rows.first().row())];
    }

    // Windows open, close and change their title while the list is open.
    void Fill(const X11Target* selected)
    {
        auto now = ListX11Targets();
        const auto same = [](const X11Target& a, const X11Target& b) { return a.SameAs(b) && a.label == b.label; };
        if (std::equal(now.begin(), now.end(), targets_.begin(), targets_.end(), same)) return;
        int row = -1;
        for (size_t i = 0; selected && i < now.size(); ++i)
            if (now[i].SameAs(*selected)) row = int(i);
        const bool gone = selected && row < 0;
        {
            const QSignalBlocker quiet(list_); // The preview goes on when the same one is still selected.
            targets_ = std::move(now);
            list_->clear();
            for (const auto& target : targets_) list_->addItem(QString::fromStdString(target.label));
            list_->setCurrentRow(row);
        }
        if (gone) Preview();
    }

    void Preview()
    {
        capture_ = nullptr;
        problem_.clear();
        std::string problem;
        if (const X11Target* const target = Selected()) capture_ = X11Capture::Open(*target, hide_, problem);
        problem_ = QString::fromStdString(problem);
        Look();
    }

    void Look()
    {
        const bool ended = capture_ && capture_->Ended();
        const X11Target* const target = Selected();
        use_->setEnabled(capture_ && !ended);
        picture_->Show(capture_ ? capture_->Newest() : nullptr,
                       !target                ? QStringLiteral("Choose a monitor or a window")
                       : !problem_.isEmpty()  ? problem_
                       : ended                ? QString::fromStdString(X11Gone(target->window))
                                              : QStringLiteral("No picture (is the window minimised?)"));
    }

    void Use()
    {
        const X11Target* const target = Selected();
        if (!target || !capture_ || capture_->Ended()) return;
        chosen_(*target, std::move(capture_));
        accept();
    }

    const Chosen chosen_;
    bool hide_;
    std::vector<X11Target> targets_;
    std::unique_ptr<X11Capture> capture_;
    QString problem_;
    QListWidget* list_;
    SourcePicture* picture_;
    QPushButton* use_;
    QTimer pictures_, lists_;
};

bool OnX11()
{
    return QGuiApplication::platformName() == QStringLiteral("xcb") && qEnvironmentVariable("XDG_SESSION_TYPE") != QStringLiteral("wayland");
}

X11Screen::X11Screen() = default;

X11Screen::~X11Screen()
{
    delete picker_;
}

void X11Screen::Choose()
{
    if (!picker_ || !picker_->isVisible()) { // One that was closed can still be there for a moment.
        picker_ = new X11Picker(now_ ? &target_ : nullptr, hide_, [this](const X11Target& target, std::unique_ptr<X11Capture> capture) {
            Use(target, std::move(capture));
        });
        connect(picker_, &QDialog::rejected, this, &Screen::cancelled);
    }
    picker_->show();
    picker_->raise();
    picker_->activateWindow();
}

void X11Screen::Use(const X11Target& target, std::unique_ptr<X11Capture> capture)
{
    X11Capture* const own = capture.get();
    target_ = target;
    connect(own, &X11Capture::ended, own, [this, own] { Ended(own); });
    own->SetHideTitleBar(hide_);
    own->SetActive(needed_);
    Replace(std::move(capture));
    emit shown();
    if (own->Ended()) Ended(own); // Before anybody listened.
}

void X11Screen::Ended(const X11Capture* capture)
{
    if (capture != now_.get()) return;
    Replace(nullptr);
    emit ended(QString::fromStdString(X11Gone(target_.window)));
}

void X11Screen::Stop() { Replace(nullptr); }

// The one of before goes later, because this is also called from inside of it.
void X11Screen::Replace(std::unique_ptr<X11Capture> capture)
{
    {
        const std::lock_guard hold(lock_);
        std::swap(capture, now_);
    }
    if (capture) capture.release()->deleteLater();
}

void X11Screen::SetNeeded(bool needed)
{
    needed_ = needed;
    if (now_) now_->SetActive(needed);
}

void X11Screen::SetHideTitleBar(bool hide)
{
    hide_ = hide;
    if (now_) now_->SetHideTitleBar(hide);
    if (picker_) picker_->SetHideTitleBar(hide);
}

std::shared_ptr<const Image> X11Screen::Newest() const
{
    const std::lock_guard hold(lock_);
    return now_ ? now_->Newest() : nullptr;
}

Screen::Kind X11Screen::Now() const
{
    return !now_ ? Kind::Nothing : now_->IsWindow() ? Kind::Window : Kind::Monitor;
}

}
