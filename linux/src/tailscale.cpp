#include "tailscale.h"

#include <QElapsedTimer>
#include <QProcess>

namespace deskcam {

namespace {
constexpr int kAnswerMs = 5000, kLookMs = 20; // How long to wait, and how often to look whether to stop waiting.
constexpr qint64 kMaxAnswer = 16 * 1024 * 1024;

std::optional<std::string> Run(const QString& program, const QStringList& arguments, const std::atomic<bool>& cancel)
{
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(program, arguments, QIODevice::ReadOnly);
    QElapsedTimer time;
    time.start();
    while (process.state() != QProcess::NotRunning && !process.waitForFinished(kLookMs)) {
        if (!cancel && time.elapsed() < kAnswerMs && process.bytesAvailable() <= kMaxAnswer) continue;
        process.kill();
        process.waitForFinished(1000);
        return std::nullopt;
    }
    if (process.error() == QProcess::FailedToStart || process.exitStatus() != QProcess::NormalExit || process.exitCode())
        return std::nullopt;
    return process.readAllStandardOutput().toStdString();
}
}

Tailscale TailscaleCommand(const QString& program)
{
    return [program](const QStringList& arguments, const std::atomic<bool>& cancel) { return Run(program, arguments, cancel); };
}

Json AskTailscale(const Tailscale& tailscale, const QStringList& arguments, const std::atomic<bool>& cancel)
{
    const auto answer = tailscale(arguments, cancel);
    return answer ? Json::Parse(*answer).value_or(Json{}) : Json{};
}

Checked CheckOtherEnd(const Tailscale& tailscale, const std::string& address, uint16_t port, const std::atomic<bool>& cancel) noexcept
{
    Checked checked;
    try {
        const Json status = AskTailscale(tailscale, { QStringLiteral("status"), QStringLiteral("--json") }, cancel);
        const Json whois = AskTailscale(tailscale, { QStringLiteral("whois"), QStringLiteral("--json"), QStringLiteral("--proto"),
            QStringLiteral("tcp"), QStringLiteral("%1:%2").arg(QString::fromStdString(address)).arg(port) }, cancel);
        checked.who = Identify(address, status, whois);
        if (checked.who) checked.link = LinkTo(checked.who.id, status);
    } catch (...) {
        checked = {};
        checked.who.refusal = "unknown";
    }
    return checked;
}

QString ShownName(const std::string& utf8)
{
    constexpr qsizetype kMax = 40;
    QList<char32_t> plain;
    for (const char32_t c : QString::fromStdString(utf8).toStdU32String()) {
        // Without control characters, and those that turn the direction of the text around.
        if (c >= 0x20 && !(c >= 0x7F && c < 0xA0) && !(c >= 0x200B && c <= 0x200F) && !(c >= 0x2028 && c <= 0x202E)
            && !(c >= 0x2060 && c <= 0x206F) && c != 0xFEFF)
            plain << c;
    }
    if (plain.isEmpty()) return QStringLiteral("A machine without a name");
    if (plain.size() <= kMax) return QString::fromUcs4(plain.constData(), plain.size());
    return QString::fromUcs4(plain.constData(), kMax - 1) + QChar(0x2026);
}

}
