// icons <deskcam.ico> <folder>: writes the pictures of the icon as <size>.png, which desktops want one by one. Only
// used while DeskCam is built.
#include <QCoreApplication>
#include <QImageReader>
#include <cstdio>

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    if (argc != 3) return 2;
    QImageReader reader(QString::fromLocal8Bit(argv[1]));
    for (int i = 0; i < reader.imageCount(); ++i) {
        const QImage image = reader.jumpToImage(i) ? reader.read() : QImage();
        if (image.isNull() || !image.save(QStringLiteral("%1/%2.png").arg(QString::fromLocal8Bit(argv[2])).arg(image.width()))) {
            std::fprintf(stderr, "%s: picture %d of the icon cannot be read or written\n", argv[1], i);
            return 1;
        }
    }
    return reader.imageCount() ? 0 : 1;
}
