// deskcam_meter for Linux: the half of `bun run linux:desktop --measure` that runs on the X11 desktop beside DeskCam.
//
//   deskcam_meter window [--width 1280] [--seconds 90]
//       A busy window, like those of the Mac (mac/Tests/e2e/busy.swift) and of Windows (tests/busy_window.h): small text
//       that scrolls up, a grainy picture that moves sideways, all of it somewhere else every 5 seconds, and the clock
//       of this computer as squares in the top left corner. It says "ready" when it is there.
//   deskcam_meter watch <x> <y> <width> <height> <process> [--seconds 60]
//       Reads DeskCam's preview off the screen, at this place, and prints the lines of tests/meter.cpp:
//       "frame <seen, us> <shown, ms, or 0> <1 if black>" for each new picture, and
//       "cpu <time, us> <seconds used so far>" for this process.
//   deskcam_meter clock
//       The time in ms, for every line read.
#include "busy.h"

#include <QApplication>
#include <QFile>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include <xcb/shm.h>
#include <xcb/xcb.h>

using namespace deskcam::testing;
using namespace std::chrono_literals;

namespace {
int64_t Now() // Microseconds since 1970, as the other two count them.
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

class Busy : public QWidget {
public:
    explicit Busy(int width) : picture_(width)
    {
        setWindowTitle(QStringLiteral("DeskCam test, busy"));
        setFixedSize(picture_.Width(), picture_.Height());
        setAttribute(Qt::WA_OpaquePaintEvent);
        timer_.setTimerType(Qt::PreciseTimer);
        connect(&timer_, &QTimer::timeout, this, qOverload<>(&QWidget::update));
        timer_.start(16);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        picture_.Paint(painter, Now() / 1000);
    }

private:
    const BusyPicture picture_;
    QTimer timer_;
};

// A part of the screen, as it is now.
class Screen {
public:
    Screen(int x, int y, int width, int height)
        : x_(x), y_(y), width_(width), height_(height), c_(xcb_connect(nullptr, nullptr)), segment_(xcb_generate_id(c_)),
          root_(xcb_setup_roots_iterator(xcb_get_setup(c_)).data->root), id_(shmget(IPC_PRIVATE, size_t(width) * height * 4, IPC_CREAT | 0600)),
          pixels_(static_cast<const uint8_t*>(shmat(id_, nullptr, 0)))
    {
        xcb_shm_attach(c_, segment_, uint32_t(id_), 0);
        free(xcb_get_input_focus_reply(c_, xcb_get_input_focus(c_), nullptr)); // Until it is attached.
        shmctl(id_, IPC_RMID, nullptr);
    }
    ~Screen()
    {
        shmdt(pixels_);
        xcb_disconnect(c_);
    }
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    // The first lines only, or all of it. BGRX. Null when the screen gives none.
    const uint8_t* Take(int lines)
    {
        const std::unique_ptr<xcb_shm_get_image_reply_t, decltype(&free)> reply(xcb_shm_get_image_reply(c_,
            xcb_shm_get_image(c_, root_, int16_t(x_), int16_t(y_), uint16_t(width_), uint16_t(lines), ~0u, XCB_IMAGE_FORMAT_Z_PIXMAP, segment_, 0), nullptr), free);
        return reply ? pixels_ : nullptr;
    }
    int Width() const { return width_; }
    int Height() const { return height_; }

private:
    const int x_, y_, width_, height_;
    xcb_connection_t* const c_;
    const xcb_shm_seg_t segment_;
    const xcb_window_t root_;
    const int id_;
    const uint8_t* const pixels_;
};

bool IsBlack(const uint8_t* bgrx, size_t pixels)
{
    for (size_t i = 0; i < pixels; ++i)
        if (bgrx[i * 4] > 8 || bgrx[i * 4 + 1] > 8 || bgrx[i * 4 + 2] > 8) return false;
    return true;
}

double SecondsUsed(const QString& process)
{
    QFile file(QStringLiteral("/proc/%1/stat").arg(process));
    if (!file.open(QIODevice::ReadOnly)) return 0;
    const auto words = QString::fromLatin1(file.readAll()).section(QStringLiteral(") "), -1).split(QLatin1Char(' '));
    return double(words.value(11).toLongLong() + words.value(12).toLongLong()) / double(sysconf(_SC_CLK_TCK));
}

int Watch(const QStringList& place, int seconds)
{
    Screen screen(place[0].toInt(), place[1].toInt(), place[2].toInt(), place[3].toInt());
    const int width = screen.Width(), cell = width / kSquaresInARow;
    std::printf("ready\n");
    std::fflush(stdout);
    std::vector<uint8_t> luma(size_t(width) * cell);
    uint64_t last = 0;
    bool wasBlack = false;
    int64_t nextCpu = 0;
    for (const int64_t end = Now() + int64_t(seconds) * 1'000'000; Now() < end; std::this_thread::sleep_for(3ms)) {
        const uint8_t* strip = screen.Take(cell);
        const int64_t seen = Now();
        if (!strip) {
            std::fprintf(stderr, "the screen gives no picture of this place\n");
            return 1;
        }
        bool black = IsBlack(strip, luma.size());
        // As bright as in the pictures of the camera, from 16 to 235. The squares are grey.
        for (size_t i = 0; i < luma.size(); ++i) luma[i] = uint8_t(16 + strip[i * 4 + 1] * 219 / 255);
        const uint64_t shown = black ? 0 : TimeShown(luma.data(), uint32_t(width));
        if (black) black = IsBlack(screen.Take(screen.Height()), size_t(width) * screen.Height());
        // This looks more often than pictures come. One that cannot be read may be half drawn, so it is said only when
        // the next one cannot be either.
        if ((shown && shown != last) || black != wasBlack) std::printf("frame %lld %llu %d\n", static_cast<long long>(seen), static_cast<unsigned long long>(shown), black);
        if (shown) last = shown;
        wasBlack = black;
        if (seen >= nextCpu) {
            nextCpu = seen + 1'000'000;
            std::printf("cpu %lld %.4f\n", static_cast<long long>(seen), SecondsUsed(place[4]));
        }
        std::fflush(stdout);
    }
    return 0;
}
}

int main(int count, char** words)
{
    const std::string what = count > 1 ? words[1] : "";
    if (what == "clock") {
        for (std::string line; std::getline(std::cin, line);) {
            std::printf("%.3f\n", double(Now()) / 1000);
            std::fflush(stdout);
        }
        return 0;
    }
    QStringList rest(words + std::min(count, 2), words + count);
    const auto take = [&rest](const QString& name, int otherwise) {
        const auto at = rest.indexOf(name);
        if (at < 0 || at + 1 >= rest.size()) return otherwise;
        const int value = rest[at + 1].toInt();
        rest.remove(at, 2);
        return value;
    };
    if (what == "watch") {
        const int seconds = take(QStringLiteral("--seconds"), 60);
        if (rest.size() == 5) return Watch(rest, seconds);
    }
    if (what == "window") {
        QApplication qt(count, words);
        Busy window(take(QStringLiteral("--width"), 1280));
        window.show();
        QTimer::singleShot(500, [] {
            std::printf("ready\n");
            std::fflush(stdout);
        });
        QTimer::singleShot(take(QStringLiteral("--seconds"), 90) * 1000, &qt, &QCoreApplication::quit); // Never left behind.
        return QApplication::exec();
    }
    std::fprintf(stderr, "use: deskcam_meter window | watch <x> <y> <width> <height> <process> | clock\n");
    return 2;
}
