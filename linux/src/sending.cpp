#include "sending.h"

#include "composer.h"
#include "receiving.h" // For MenuText and TailscaleOf.

#include <optional>
#include <utility>

namespace deskcam {

namespace {
// What the sender takes, in the size that the other machine wants.
class SentPictures : public Pictures {
public:
    explicit SentPictures(const OwnPicture& own) : own_(own) {}

    bool Next(Size size, std::vector<uint8_t>& i420) override
    {
        auto image = own_.Now();
        const bool other = !composer_ || !(size == size_);
        if (!other && image == image_) return false;
        if (other) composer_.emplace(size), size_ = size;
        const auto finished = composer_->Compose(image ? image->View() : Picture{});
        i420.assign(finished.begin(), finished.end());
        image_ = std::move(image);
        return true;
    }
    void Rest() override
    {
        composer_.reset();
        image_ = nullptr;
    }

private:
    const OwnPicture& own_;
    std::optional<Composer> composer_;
    Size size_;
    std::shared_ptr<const Image> image_; // Nothing for black.
};
}

void OwnPicture::SetOn(bool on)
{
    if (on == on_) return; // Written only here, on this thread.
    auto newest = on ? source_() : nullptr;
    const std::lock_guard hold(lock_);
    on_ = on;
    old_ = std::move(newest);
}

std::shared_ptr<const Image> OwnPicture::Now() const
{
    auto newest = source_();
    const std::lock_guard hold(lock_);
    return on_ && newest != old_ ? newest : nullptr;
}

Sending::Sending(const Instance& instance, OwnPicture::Source source)
    : instance_(instance), picture_(std::move(source)), stop_(QStringLiteral("Stop sending"))
{
    stop_.setVisible(false);
    connect(&stop_, &QAction::triggered, this, &Sending::SwitchOff);
}

Sending::~Sending()
{
    over_ = true;
    if (look_.valid()) look_.wait();
}

void Sending::AddTo(QMenu& menu)
{
    QMenu* const list = menu.addMenu(QStringLiteral("Send to"));
    list->addAction(QStringLiteral("Looking for your machines..."))->setEnabled(false);
    lists_ << list;
    listed_.clear();
    menu.addAction(&stop_);
    // Not every desktop tells of both.
    connect(&menu, &QMenu::aboutToShow, this, &Sending::Look);
    connect(list, &QMenu::aboutToShow, this, &Sending::Look);
}

// Tailscale takes some tens of milliseconds, or 5 seconds when it hangs, so no menu waits for it. The list of before
// stays until the answer is there.
void Sending::Look()
{
    if (looking_ || IsOn()) return;
    looking_ = true;
    look_ = std::async(std::launch::async, [this, ask = TailscaleOf(instance_)] {
        Peers found;
        try {
            found = OwnMachines(AskTailscale(ask, { QStringLiteral("status"), QStringLiteral("--json") }, over_));
        } catch (const std::exception&) {
            found = { "tailscale-off", {} };
        }
        QMetaObject::invokeMethod(this, [this, found = std::move(found)] {
            looking_ = false;
            List(found);
        }, Qt::QueuedConnection);
    });
}

void Sending::List(const Peers& found)
{
    QStringList now{ QString::fromStdString(found.refusal) };
    for (const auto& machine : found.machines)
        now << QString::fromStdString(machine.id + '\n' + machine.name + '\n' + machine.address) + (machine.online ? QStringLiteral("\n+") : QString());
    if (now == listed_) return; // One of the lists is probably open.
    listed_ = now;
    for (QMenu* const list : lists_) {
        list->clear();
        const auto say = [&](const QString& text) { list->addAction(MenuText(text))->setEnabled(false); };
        if (found.refusal == "self-tagged") say(QStringLiteral("This computer has a Tailscale tag, so it belongs to no user"));
        else if (!found.refusal.empty()) say(QStringLiteral("Tailscale is not running"));
        else if (found.machines.empty()) say(QStringLiteral("No other computer of yours in Tailscale"));
        for (const auto& machine : found.machines) {
            const QString name = ShownName(machine.name);
            if (machine.online) connect(list->addAction(MenuText(name)), &QAction::triggered, this, [this, machine] { SwitchOn(machine); });
            else say(name + QStringLiteral(" (offline)"));
        }
    }
}

void Sending::SwitchOn(const Peer& to)
{
    if (IsOn()) return;
    SenderOptions options;
    options.tailscale = TailscaleOf(instance_);
    options.port = instance_.otherPort;
    if (instance_.tailscaleForTests) options.address = "127.0.0.1";
    sender_ = std::make_unique<FeedSender>(std::move(options), to, std::make_unique<SentPictures>(picture_),
        [this] { QMetaObject::invokeMethod(this, [this] { Changed(); }, Qt::QueuedConnection); });
    status_ = sender_->Status();
    sleep_ = std::make_unique<SleepWatch>();
    connect(sleep_.get(), &SleepWatch::sleeps, this, [this] { sender_->Sleep(); });
    connect(sleep_.get(), &SleepWatch::woke, this, [this] { sender_->Wake(); });
    stop_.setVisible(true);
    for (QMenu* const list : lists_) list->menuAction()->setVisible(false);
    emit changed();
}

void Sending::SwitchOff()
{
    if (!IsOn()) return;
    sleep_ = nullptr;
    sender_ = nullptr;
    status_ = {};
    stop_.setVisible(false);
    for (QMenu* const list : lists_) list->menuAction()->setVisible(true);
    emit changed();
}

QString Sending::Line() const
{
    return IsOn() || status_.state == SenderStatus::State::Off ? StatusLine(status_) : QString();
}

void Sending::Changed()
{
    if (!sender_) return; // From before it was switched off.
    const SenderStatus now = sender_->Status();
    if (now.state != SenderStatus::State::Off) {
        status_ = now;
        emit changed();
        return;
    }
    SwitchOff();
    status_ = now;
    emit changed();
    emit stopped(now.reason);
}

}
