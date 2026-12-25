#include "screen_source.h"

#include <utility>

namespace deskcam {

namespace {
// Closing the window and the desktop's "stop sharing" look the same from here.
QString Gone(bool window)
{
    return window ? QStringLiteral("The window was closed or is no longer shared. Choose another source.")
                  : QStringLiteral("The monitor is gone or no longer shared. Choose another source.");
}
}

// The last to go is the QObject, and with it what PipeWire's thread still had to say.
struct ScreenSource::Source : QObject {
    bool window = false;
    std::unique_ptr<PortalSession> session;
    std::unique_ptr<PwStream> stream;
};

ScreenSource::ScreenSource(const QDBusConnection& bus) : bus_(bus) {}

ScreenSource::~ScreenSource() = default;

void ScreenSource::Choose(const QString& window)
{
    if (!asked_) asked_ = MakeSource(window);
}

std::unique_ptr<ScreenSource::Source> ScreenSource::MakeSource(const QString& window)
{
    auto source = std::make_unique<Source>();
    source->session = std::make_unique<PortalSession>(bus_, PortalSession::Answers{
        [this](const PortalSession::Pick& pick) { Picked(pick); },
        [this] {
            Drop(asked_);
            emit cancelled();
        },
        [this](const QString& why) {
            Drop(asked_);
            emit failed(why);
        },
        [this, own = source.get()] { Ended(own); },
    });
    source->session->Ask(window);
    return source;
}

void ScreenSource::Picked(const PortalSession::Pick& pick)
{
    Drop(next_);
    next_ = std::move(asked_);
    Source* const own = next_.get();
    own->window = pick.window;
    const auto here = [this, own](void (ScreenSource::*what)(const Source*)) {
        return [this, own, what] {
            QMetaObject::invokeMethod(own, [this, own, what] { (this->*what)(own); }, Qt::QueuedConnection);
        };
    };
    std::string problem;
    own->stream = PwStream::Open(pick.target, { here(&ScreenSource::First), here(&ScreenSource::Ended) }, problem);
    if (own->stream) return;
    Drop(next_);
    emit failed(QString::fromStdString(problem));
}

void ScreenSource::First(const Source* source)
{
    if (source != next_.get()) return;
    std::unique_ptr<Source> before = std::move(next_);
    {
        const std::lock_guard hold(lock_);
        std::swap(before, now_);
    }
    Drop(before);
    now_->stream->SetActive(needed_); // Until now it was on, because it had to show something first.
    emit shown();
}

void ScreenSource::Ended(const Source* source)
{
    const bool window = source->window;
    if (source == next_.get()) {
        Drop(next_);
        if (now_)
            emit failed(QStringLiteral("The new source gave no picture."));
        else
            emit ended(Gone(window));
    } else if (source == now_.get()) {
        Drop(now_);
        // Another one was picked already, and is about to be there.
        if (!next_) emit ended(Gone(window));
    }
}

// Later, because this is also called from inside of what is dropped.
void ScreenSource::Drop(std::unique_ptr<Source>& source)
{
    const std::lock_guard hold(lock_);
    if (source) source.release()->deleteLater();
}

void ScreenSource::Stop()
{
    Drop(next_);
    Drop(now_);
}

void ScreenSource::SetNeeded(bool needed)
{
    needed_ = needed;
    if (now_) now_->stream->SetActive(needed);
}

ScreenSource::Kind ScreenSource::Now() const
{
    return !now_ ? Kind::Nothing : now_->window ? Kind::Window : Kind::Monitor;
}

std::shared_ptr<const Image> ScreenSource::Newest() const
{
    const std::lock_guard hold(lock_);
    return now_ ? now_->stream->Newest() : nullptr;
}

}
