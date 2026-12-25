// The picture of the busy window, like those of the Mac (mac/Tests/e2e/busy.swift) and of Windows
// (tests/busy_window.h): small text that scrolls up, a grainy picture that moves sideways, all of it somewhere else
// every 5 seconds, and a clock as squares in the top left corner. Needs a QGuiApplication, for the font.
#pragma once
#include "../../tests/time_squares.h"

#include <QImage>
#include <QPainter>
#include <QRandomGenerator>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace deskcam::testing {

class BusyPicture {
public:
    // The same for the same `seed`.
    explicit BusyPicture(int width, quint32 seed = QRandomGenerator::global()->generate()) : width_(width), height_(width * 9 / 16)
    {
        QRandomGenerator random(seed);
        const int left = int(std::lround(width * 0.62));
        words_ = Words(left, height_, random);
        cloth_ = Cloth(width - left, height_, random);
    }
    int Width() const { return width_; }
    int Height() const { return height_; }

    // As it is at this time, in milliseconds since 1970, which the squares then say. With `shift`, all of it is
    // somewhere else that many milliseconds earlier.
    void Paint(QPainter& painter, int64_t ms, int64_t shift = 0) const
    {
        const double time = double(ms + shift) / 1e3, now = std::fmod(time, 1e6) + std::floor(time / 5) * 1.7;
        const int up = int(std::fmod(now * 180, words_.height())), aside = int(std::fmod(now * 120, cloth_.width()));
        painter.setClipRect(0, 0, words_.width(), height_);
        painter.drawImage(0, -up, words_);
        painter.drawImage(0, words_.height() - up, words_);
        painter.setClipRect(words_.width(), 0, cloth_.width(), height_);
        painter.drawImage(words_.width() - aside, 0, cloth_);
        painter.drawImage(words_.width() - aside + cloth_.width(), 0, cloth_);
        painter.setClipping(false);
        const int cell = width_ / kSquaresInARow;
        const uint64_t code = SquaresOf(uint64_t(ms));
        for (int i = 0; i < kSquares; ++i)
            painter.fillRect(i * cell, 0, cell, cell, code >> (kSquares - 1 - i) & 1 ? Qt::white : Qt::black);
    }
    // Blue, green, red and one byte that means nothing, for each pixel.
    QImage At(int64_t ms, int64_t shift = 0) const
    {
        QImage image(width_, height_, QImage::Format_RGB32);
        QPainter painter(&image);
        Paint(painter, ms, shift);
        return image;
    }

private:
    static QImage Words(int width, int height, QRandomGenerator& random)
    {
        const QStringList some{ "let", "frame", "if", "return", "decoder", "=", "size.width", "+", "func", "0x47653", "queue", "{", "}",
                                "await", "// why", "\"text\"", "guard", "->", "picture", "[i]" };
        const QList<QColor> colours{ Qt::white, "#5ac8fa", "#ff2d55", "#ffcc00", "#34c759", Qt::lightGray };
        QImage image(width, height, QImage::Format_RGB32);
        image.fill(QColor(28, 31, 38));
        QPainter painter(&image);
        QFont font(QStringLiteral("monospace"));
        font.setPixelSize(12);
        painter.setFont(font);
        for (int y = 13; y < height; y += 16)
            for (int x = 8 + 24 * random.bounded(5); x < width;) {
                const QString word = some[random.bounded(int(some.size()))] + ' ';
                painter.setPen(colours[random.bounded(int(colours.size()))]);
                painter.drawText(x, y, word);
                x += painter.fontMetrics().horizontalAdvance(word);
            }
        return image;
    }
    static QImage Cloth(int width, int height, QRandomGenerator& random)
    {
        QImage image(width, height, QImage::Format_RGB32);
        for (int y = 0; y < height; ++y) {
            auto* const line = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < width; ++x) {
                const double a = double(x) / width * 2 * M_PI, b = double(y) / height * 2 * M_PI, grain = random.bounded(28.0) - 14;
                int part[3];
                for (int i = 0; i < 3; ++i) {
                    const double phase = i * 2.1;
                    part[i] = int(std::clamp(128 + 60 * std::sin(3 * a + phase + 2 * std::sin(2 * b)) + 30 * std::sin(11 * a + 7 * b + phase) + grain, 0.0, 255.0));
                }
                line[x] = qRgb(part[0], part[1], part[2]);
            }
        }
        return image;
    }

    int width_, height_;
    QImage words_, cloth_;
};

}
