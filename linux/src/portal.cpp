#include "portal.h"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDBusUnixFileDescriptor>
#include <fcntl.h>
#include <utility>

namespace deskcam {

namespace {
const QString kService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString kScreenCast = QStringLiteral("org.freedesktop.portal.ScreenCast");
const QString kRequest = QStringLiteral("org.freedesktop.portal.Request");
const QString kSession = QStringLiteral("org.freedesktop.portal.Session");
const QString kApp = QStringLiteral("io.github.princemanjee.deskcam");

constexpr uint kMonitor = 1, kWindow = 2;     // Kinds of sources.
constexpr uint kPointerInPicture = 2;         // A kind of pointer.
constexpr uint kDone = 0, kCancelled = 1;     // Answers of the user.

QString None() { return QStringLiteral("This desktop does not let DeskCam show a window or monitor."); }
QString Broken() { return QStringLiteral("The desktop's dialog for windows and monitors does not work."); }

QDBusMessage Message(const QString& path, const QString& interface, const QString& method)
{
    return QDBusMessage::createMethodCall(kService, path, interface, method);
}

// Calls done(reply) later, unless `owner` is gone by then.
template <class F> void Later(const QDBusPendingCall& call, QObject* owner, F done)
{
    auto* const watcher = new QDBusPendingCallWatcher(call, owner);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, owner, [done](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        done(*w);
    });
}

// The first stream of the answer to Start: a list of numbers, each with its properties.
bool FirstStream(const QVariant& streams, uint& node, QVariantMap& about)
{
    if (!streams.canConvert<QDBusArgument>()) return false;
    const auto list = streams.value<QDBusArgument>();
    if (list.currentSignature() != QStringLiteral("a(ua{sv})")) return false;
    list.beginArray();
    const bool any = !list.atEnd();
    if (any) {
        list.beginStructure();
        list >> node >> about;
        list.endStructure();
    }
    list.endArray(); // Always, or Qt loses the memory of it.
    return any;
}
}

PortalSession::PortalSession(const QDBusConnection& bus, Answers answers) : bus_(bus), answers_(std::move(answers))
{
    // Without this, a portal that stops while its dialog is open would never answer.
    auto* const watcher = new QDBusServiceWatcher(kService, bus_, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, &PortalSession::OnClosed);
}

PortalSession::~PortalSession()
{
    if (!request_.isEmpty()) bus_.asyncCall(Message(request_, kRequest, QStringLiteral("Close")));
    if (!session_.isEmpty()) bus_.asyncCall(Message(session_, kSession, QStringLiteral("Close")));
}

void PortalSession::Ask(const QString& window)
{
    parent_ = window;

    // So that the dialog can say who asks. Before anything else, and no harm where it is missing or already done.
    auto hello = Message(kPath, QStringLiteral("org.freedesktop.host.portal.Registry"), QStringLiteral("Register"));
    hello << kApp << QVariantMap();
    bus_.asyncCall(hello);

    auto offers = Message(kPath, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("GetAll"));
    offers << kScreenCast;
    Later(bus_.asyncCall(offers), this, [this](const QDBusPendingReply<QVariantMap>& reply) {
        if (over_) return;
        reply.isError() ? Fail(None()) : Create(reply.value());
    });
}

// Each call is answered twice: at once, that it came, and by a signal when it is done.
void PortalSession::Call(const QString& method, QVariantList arguments, QVariantMap options,
                         std::function<void(const QVariantMap&)> then)
{
    static uint count = 0;
    const QString token = QStringLiteral("deskcam%1").arg(++count);
    const QString me = bus_.baseService().mid(1).replace(QLatin1Char('.'), QLatin1Char('_'));
    request_ = kPath + QStringLiteral("/request/%1/%2").arg(me, token);
    then_ = std::move(then);
    // First, because the signal can come before the answer to the call.
    bus_.connect(kService, request_, kRequest, QStringLiteral("Response"), this, SLOT(OnResponse(uint, QVariantMap)));

    options.insert(QStringLiteral("handle_token"), token);
    arguments.append(options);
    auto message = Message(kPath, kScreenCast, method);
    message.setArguments(arguments);
    Later(bus_.asyncCall(message), this, [this, request = request_](const QDBusPendingReply<QDBusObjectPath>& reply) {
        if (over_ || !reply.isError() || request != request_) return;
        Forget();
        Fail(Broken());
    });
}

void PortalSession::Forget()
{
    bus_.disconnect(kService, request_, kRequest, QStringLiteral("Response"), this,
                    SLOT(OnResponse(uint, QVariantMap)));
    request_.clear();
}

void PortalSession::OnResponse(uint code, const QVariantMap& results)
{
    if (over_ || request_.isEmpty()) return;
    Forget();
    const auto then = std::exchange(then_, nullptr);
    if (code == kDone) return then(results);
    if (code == kCancelled) return End(answers_.cancelled);
    Fail(Broken());
}

void PortalSession::Create(const QVariantMap& offers)
{
    static uint count = 0;
    const QVariantMap options{ { QStringLiteral("session_handle_token"),
                                 QStringLiteral("deskcam%1").arg(++count) } };
    Call(QStringLiteral("CreateSession"), {}, options, [this, offers](const QVariantMap& results) {
        // The portal says it as text, though it is a path.
        const QVariant handle = results.value(QStringLiteral("session_handle"));
        session_ = handle.canConvert<QDBusObjectPath>() ? handle.value<QDBusObjectPath>().path() : handle.toString();
        if (!session_.startsWith(kPath + QStringLiteral("/session/"))) {
            session_.clear();
            return Fail(Broken());
        }
        bus_.connect(kService, session_, kSession, QStringLiteral("Closed"), this, SLOT(OnClosed()));
        Select(offers);
    });
}

void PortalSession::Select(const QVariantMap& offers)
{
    const uint kinds = offers.value(QStringLiteral("AvailableSourceTypes")).toUInt() & (kMonitor | kWindow);
    if (!kinds) return Fail(None());
    QVariantMap options{ { QStringLiteral("types"), kinds }, { QStringLiteral("multiple"), false } };
    if (offers.value(QStringLiteral("AvailableCursorModes")).toUInt() & kPointerInPicture)
        options.insert(QStringLiteral("cursor_mode"), kPointerInPicture);
    Call(QStringLiteral("SelectSources"), { QVariant::fromValue(QDBusObjectPath(session_)) }, options,
         [this](const QVariantMap&) { Start(); });
}

void PortalSession::Start()
{
    // The dialog is open from here on, for as long as the user likes.
    Call(QStringLiteral("Start"), { QVariant::fromValue(QDBusObjectPath(session_)), parent_ }, {},
         [this](const QVariantMap& results) { Open(results); });
}

void PortalSession::Open(const QVariantMap& results)
{
    Pick pick;
    QVariantMap about;
    if (!FirstStream(results.value(QStringLiteral("streams")), pick.target.node, about)) return Fail(Broken());
    pick.window = about.value(QStringLiteral("source_type")).toUInt() == kWindow;
    if (const QVariant serial = about.value(QStringLiteral("pipewire-serial")); serial.isValid())
        pick.target.serial = serial.toULongLong();

    auto message = Message(kPath, kScreenCast, QStringLiteral("OpenPipeWireRemote"));
    message << QVariant::fromValue(QDBusObjectPath(session_)) << QVariantMap();
    Later(bus_.asyncCall(message), this, [this, pick](const QDBusPendingReply<QDBusUnixFileDescriptor>& reply) {
        if (over_) return;
        Pick opened = pick;
        // Qt closes its own when the reply is gone.
        if (!reply.isError()) opened.target.remote = fcntl(reply.value().fileDescriptor(), F_DUPFD_CLOEXEC, 3);
        if (opened.target.remote < 0) return Fail(Broken());
        answered_ = true;
        if (answers_.picked) answers_.picked(opened);
    });
}

void PortalSession::OnClosed()
{
    if (over_) return;
    session_.clear();
    if (!answered_) return Fail(Broken());
    End(answers_.closed);
}

void PortalSession::End(const std::function<void()>& tell)
{
    over_ = true;
    if (tell) tell();
}

void PortalSession::Fail(const QString& why)
{
    End([&] { if (answers_.failed) answers_.failed(why); });
}

}
