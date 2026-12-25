#include "receiving.h"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace deskcam {

namespace {
// Every way out but the button Allow means Refuse: Return, Space, Escape, and closing it. It does not take the keyboard
// where the desktop lets a window choose that, so nobody allows a machine by typing.
class Question : public QDialog {
public:
    explicit Question(const QString& machine)
    {
        setWindowTitle(QStringLiteral("DeskCam"));
        setAttribute(Qt::WA_ShowWithoutActivating);
        setWindowFlag(Qt::WindowStaysOnTopHint);
        auto* const ask = new QLabel(QStringLiteral("Let %1 send its picture to this computer?").arg(machine));
        QFont bold = ask->font();
        bold.setBold(true);
        ask->setFont(bold);
        auto* const more = new QLabel(QStringLiteral("Your apps then see its picture as the DeskCam camera whenever you switch on "
            "Receive. DeskCam does not ask again for this machine; you can remove it in the DeskCam menu."));
        for (auto* const text : { ask, more }) {
            text->setTextFormat(Qt::PlainText); // The name comes from elsewhere.
            text->setWordWrap(true);
            text->setMinimumWidth(372);
        }
        auto* const buttons = new QDialogButtonBox;
        auto* const allow = buttons->addButton(QStringLiteral("Allow"), QDialogButtonBox::AcceptRole);
        auto* const refuse = buttons->addButton(QStringLiteral("Refuse"), QDialogButtonBox::RejectRole);
        allow->setAutoDefault(false);
        refuse->setDefault(true);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        auto* const all = new QVBoxLayout(this);
        all->setContentsMargins(24, 24, 24, 16);
        all->setSpacing(16);
        all->addWidget(ask);
        all->addWidget(more);
        all->addWidget(buttons);
        refuse->setFocus(); // Or it is on Allow, and Space presses that.
    }
};

}

QString MenuText(QString text) { return text.replace(QLatin1Char('&'), QStringLiteral("&&")); }

Tailscale TailscaleOf(const Instance& instance)
{
    return TailscaleCommand(instance.tailscaleForTests
        ? QCoreApplication::applicationDirPath() + QLatin1Char('/') + QLatin1String(instance.tailscaleForTests)
        : QString::fromLatin1(kTailscalePath));
}

Receiving::Receiving(const Instance& instance, Engine& engine)
    : instance_(instance), engine_(engine), machines_(QLatin1String(instance.settings)), switch_(QStringLiteral("Receive from my machines"))
{
    switch_.setCheckable(true);
    connect(&switch_, &QAction::triggered, this, [this] { IsOn() ? SwitchOff() : SwitchOn(); });
}

Receiving::~Receiving() = default;

void Receiving::AddTo(QMenu& menu)
{
    menu.addAction(&switch_);
    lists_ << menu.addMenu(QStringLiteral("Allowed machines"));
    listed_.clear();
    ListMachines();
}

void Receiving::SwitchOn()
{
    if (IsOn()) return;
    ReceiverOptions options;
    options.tailscale = TailscaleOf(instance_);
    options.port = instance_.port;
    options.loopback = instance_.tailscaleForTests != nullptr;
    status_ = {};
    engine_.SetReceiving(true);
    receiver_ = std::make_unique<Receiver>(std::move(options), machines_,
        [this](std::shared_ptr<const Finished> picture) { engine_.Show(std::move(picture)); },
        [this] { QMetaObject::invokeMethod(this, [this] { Changed(); }, Qt::QueuedConnection); });
    sleep_ = std::make_unique<SleepWatch>();
    connect(sleep_.get(), &SleepWatch::sleeps, this, [this] { receiver_->Sleep(); });
    connect(sleep_.get(), &SleepWatch::woke, this, [this] { receiver_->Wake(); });
    switch_.setChecked(true);
    emit switched(true);
}

void Receiving::SwitchOff()
{
    if (!IsOn()) return;
    TakeBack();
    sleep_ = nullptr;
    receiver_ = nullptr;
    engine_.SetReceiving(false);
    switch_.setChecked(false);
    emit switched(false);
}

QStringList Receiving::Lines() const { return StatusLines(status_); }

void Receiving::Follow(const Engine::State& state)
{
    if (receiver_) receiver_->SetCamera({ state.size, state.needed });
}

void Receiving::Changed()
{
    if (!receiver_) return; // From before it was switched off.
    using enum ReceiverStatus::State;
    const ReceiverStatus before = std::exchange(status_, receiver_->Status());
    if (status_.question != before.question) {
        TakeBack();
        if (status_.question) Ask();
    }
    ListMachines();
    emit changed();
    if (before.state == Connected && status_.state != Connected) emit ended(status_.reason);
}

void Receiving::Ask()
{
    question_ = std::make_unique<Question>(status_.name);
    connect(question_.get(), &QDialog::finished, this, [this, question = status_.question](int result) {
        if (receiver_) receiver_->Answer(question, result == QDialog::Accepted);
    });
    question_->show();
    emit asks(status_.name);
}

void Receiving::TakeBack() { question_ = nullptr; }

void Receiving::ListMachines()
{
    const auto machines = machines_.All();
    QStringList now;
    for (const auto& machine : machines) now << QString::fromStdString(machine.id);
    for (QMenu* const list : lists_) {
        list->menuAction()->setVisible(!machines.empty());
        if (now == listed_) continue; // It may be open.
        list->clear();
        for (const auto& machine : machines)
            connect(list->addAction(QStringLiteral("Remove ") + MenuText(ShownName(machine.name))), &QAction::triggered, this,
                    [this, id = machine.id] {
                        receiver_ ? receiver_->Forget(id) : machines_.Remove(id);
                        // Not from inside of the item that this takes away.
                        QMetaObject::invokeMethod(this, [this] { ListMachines(); }, Qt::QueuedConnection);
                    });
    }
    listed_ = now;
}

}
