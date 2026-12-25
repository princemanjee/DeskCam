#include "camera_source.h"

#include "loopback.h"

#include <algorithm>
#include <utility>

namespace deskcam {

namespace {
using Clock = std::chrono::steady_clock;
constexpr std::chrono::milliseconds kUnplugged{ 1000 }; // A camera fails a moment before the system says that it is gone.

const QString kNoPicture = QStringLiteral("The camera gives no picture. Choose another source.");
}

// One time that the camera is on. The last to go is the QObject, and with it what PipeWire's thread still had to say.
struct CameraSource::Opening : QObject {
    std::unique_ptr<PwStream> stream; // Nothing until the camera has said which formats it has.
};

CameraSource::CameraSource(Size size) : CameraSource(size, Times{}) {}

CameraSource::CameraSource(Size size, Times times) : times_(times), size_(size)
{
    watch_.setInterval(times_.patience / 10);
    connect(&watch_, &QTimer::timeout, this, &CameraSource::Watch);
    idle_.setSingleShot(true);
    idle_.setInterval(times_.linger);
    connect(&idle_, &QTimer::timeout, this, [this] { Close(); });
    ended_.setSingleShot(true);
    ended_.setInterval(kUnplugged);
    connect(&ended_, &QTimer::timeout, this, &CameraSource::Fail);
    reconnect_.setSingleShot(true);
    reconnect_.setInterval(times_.again);
    connect(&reconnect_, &QTimer::timeout, this, &CameraSource::Connect);
    Connect();
}

CameraSource::~CameraSource() = default;

void CameraSource::Connect()
{
    list_ = CameraList::Open([this] { QMetaObject::invokeMethod(this, &CameraSource::Listed, Qt::QueuedConnection); }, IsOwnDevice);
    if (!list_) reconnect_.start();
}

void CameraSource::Listed()
{
    if (!list_) return;
    const bool over = list_->Over();
    cameras_.clear();
    for (const auto& camera : list_->Now()) {
        const QString name = QString::fromStdString(camera.name);
        const auto taken = [&](const QString& text) {
            return std::any_of(cameras_.cbegin(), cameras_.cend(), [&](const Camera& c) { return c.name == text; });
        };
        QString text = name;
        for (int i = 2; taken(text); ++i) text = QStringLiteral("%1 (%2)").arg(name).arg(i);
        cameras_ << Camera{ camera.serial, text };
    }
    if (over) {
        list_ = nullptr;
        reconnect_.start();
    }
    const auto still = std::find_if(cameras_.cbegin(), cameras_.cend(), [&](const Camera& c) { return chosen_ && c.serial == chosen_->serial; });
    if (still != cameras_.cend()) {
        chosen_ = *still; // Its name can be another now.
    } else if (chosen_) {
        Drop();
        emit unplugged(over ? kNoPicture : QStringLiteral("The camera was unplugged. Choose another source."));
    }
    emit changed();
}

QString CameraSource::Line() const
{
    if (!chosen_) return {};
    return failing_ ? kNoPicture : QStringLiteral("Showing ") + chosen_->name;
}

void CameraSource::Choose(uint64_t serial, std::shared_ptr<const Image> before)
{
    const auto found = std::find_if(cameras_.cbegin(), cameras_.cend(), [&](const Camera& c) { return c.serial == serial; });
    if (found == cameras_.cend()) return;
    if (chosen_) before = Newest();
    const Camera camera = *found;
    Drop();
    chosen_ = camera;
    if (needed_) Open(std::move(before));
    emit changed();
}

void CameraSource::Stop()
{
    if (!chosen_) return;
    Drop();
    emit changed();
}

void CameraSource::Drop()
{
    Close();
    chosen_.reset();
    failing_ = false;
    modes_.clear();
}

void CameraSource::SetNeeded(bool needed)
{
    if (std::exchange(needed_, needed) == needed) return;
    if (!needed) {
        idle_.start();
        return;
    }
    idle_.stop();
    Retry();
}

void CameraSource::Retry()
{
    if (chosen_ && needed_ && !opening_) Open(nullptr);
}

void CameraSource::SetSize(Size size)
{
    if (std::exchange(size_, size) == size || !opening_ || !opening_->stream) return;
    std::vector<CameraFormat> formats;
    for (const auto& mode : modes_) formats.push_back(mode.format);
    if (const auto best = BestFormat(formats, size_); best && !(modes_[*best] == mode_)) Open(Newest());
}

void CameraSource::Open(std::shared_ptr<const Image> before)
{
    Close(std::move(before));
    {
        const std::lock_guard hold(lock_);
        opening_ = std::make_unique<Opening>();
    }
    const int number = ++openings_;
    since_ = Clock::now();
    watch_.start();
    list_->SetUsed(chosen_->serial, true);
    if (!modes_.empty()) return OpenStream();
    list_->AskModes(chosen_->serial, [this, number](std::vector<CameraMode> modes) {
        QMetaObject::invokeMethod(this, [this, number, modes = std::move(modes)]() mutable {
            if (!opening_ || number != openings_) return; // Too late.
            modes_ = std::move(modes);
            OpenStream();
        }, Qt::QueuedConnection);
    });
}

void CameraSource::OpenStream()
{
    std::vector<CameraFormat> formats;
    for (const auto& mode : modes_) formats.push_back(mode.format);
    const auto best = BestFormat(formats, size_);
    if (!best) return Fail();
    mode_ = modes_[*best];

    Opening* const own = opening_.get();
    const auto here = [this, own](auto what) {
        return [this, own, what] {
            QMetaObject::invokeMethod(own, [this, own, what] {
                if (own == opening_.get()) what(this);
            }, Qt::QueuedConnection);
        };
    };
    std::string ignored;
    PwStream::Target target;
    target.serial = chosen_->serial;
    target.camera = mode_;
    auto stream = PwStream::Open(target, { here([](CameraSource* self) { self->First(); }), here([](CameraSource* self) {
                                               self->ended_.start();
                                           }) }, ignored);
    if (!stream) return Fail();
    const std::lock_guard hold(lock_);
    own->stream = std::move(stream);
}

void CameraSource::Close(std::shared_ptr<const Image> before)
{
    idle_.stop();
    ended_.stop();
    watch_.stop();
    last_ = nullptr;
    std::unique_ptr<Opening> gone;
    {
        const std::lock_guard hold(lock_);
        gone = std::move(opening_);
        before_ = std::move(before);
    }
    if (!gone) return;
    gone->stream = nullptr;
    gone.release()->deleteLater(); // This is also called from inside of it.
    if (list_) list_->SetUsed(chosen_->serial, false);
}

void CameraSource::First()
{
    {
        const std::lock_guard hold(lock_);
        before_ = nullptr;
    }
    if (std::exchange(failing_, false)) emit changed();
}

void CameraSource::Watch()
{
    auto newest = opening_ && opening_->stream ? opening_->stream->Newest() : nullptr;
    if (newest != last_) {
        last_ = std::move(newest);
        since_ = Clock::now();
    } else if (Clock::now() - since_ >= times_.patience) {
        Fail();
    }
}

void CameraSource::Fail()
{
    Close();
    if (std::exchange(failing_, true)) return; // Said already.
    emit changed();
    emit failed(kNoPicture);
}

std::shared_ptr<const Image> CameraSource::Newest() const
{
    const std::lock_guard hold(lock_);
    auto image = opening_ && opening_->stream ? opening_->stream->Newest() : nullptr;
    return image ? image : before_;
}

}
