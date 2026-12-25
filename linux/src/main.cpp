// DeskCam for Linux: one running copy, with its camera.
#include "instance.h"
#include "loopback.h"
#include "menu.h"

#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QThread>
#include <cstdio>

using namespace deskcam;

namespace {
constexpr int kTries = 25, kPauseMs = 200;

enum class Start { First, Second, Failed };

// The first one gets the name. A second one asks the first to open its window. It asks again for a while, because the
// first one can be about to start or to end.
Start Claim(const Instance& instance, const QString& activation)
{
    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) return Start::Failed;
    for (int i = 0; i < kTries; ++i, QThread::msleep(kPauseMs)) {
        const QString service = QLatin1String(instance.service);
        if (QDBusConnection(bus).registerService(service)) return Start::First;
        auto show = QDBusMessage::createMethodCall(service, QLatin1String(kBusPath), QLatin1String(kAppId), QStringLiteral("Show"));
        show << activation;
        if (bus.call(show, QDBus::Block, 2000).type() == QDBusMessage::ReplyMessage) return Start::Second;
    }
    return Start::Failed;
}
}

int main(int argc, char** argv)
{
    const QString activation = qEnvironmentVariable("XDG_ACTIVATION_TOKEN"); // Before Qt takes it.
    QApplication qt(argc, argv);
    QApplication::setApplicationName(QStringLiteral("DeskCam"));
    QApplication::setApplicationVersion(QStringLiteral(DESKCAM_VERSION));
    QApplication::setDesktopFileName(QLatin1String(kAppId));
    QApplication::setQuitOnLastWindowClosed(false);
    const QStringList words = QApplication::arguments();
    const Instance& instance = !words.contains(QLatin1String(kTestCopyOption)) ? kNormalInstance
        : words.contains(QLatin1String(kSecondOption))                         ? kSecondTestInstance
                                                                               : kTestInstance;

    const Start start = Claim(instance, activation);
    if (start == Start::Second) return 0;
    if (start == Start::Failed) {
        std::fprintf(stderr, "DeskCam cannot start: it finds no message bus, or the running DeskCam does not answer.\n");
        return 1;
    }

    App app(instance, [name = instance.camera](Size size, std::string& problem) -> std::unique_ptr<CameraDevice> {
        const auto found = FindCamera(name);
        problem = found.problem;
        return found.path.empty() ? nullptr : Loopback::Open(found.path, size, problem);
    });
    QObject::connect(&app, &App::quit, &qt, &QCoreApplication::quit, Qt::QueuedConnection);
    QDBusConnection::sessionBus().registerObject(QLatin1String(kBusPath), &app, QDBusConnection::ExportScriptableSlots);
    return QApplication::exec();
}
