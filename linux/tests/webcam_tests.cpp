// An installed camera as the source, from a real device of the kernel by the desktop's own PipeWire: what the made-up one
// of camera_source_tests cannot show. Runs in the virtual machine of `bun run linux:e2e`.
#include "webcam.h"

#include "busy_wait.h"
#include "camera_source.h"

#include <QCoreApplication>

using namespace deskcam;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };

template <class F> bool Within(std::chrono::milliseconds time, F done)
{
    for (const auto end = Clock::now() + time; !done();) {
        if (Clock::now() > end) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return true;
}

struct Watcher {
    explicit Watcher(CameraSource::Times times = {}) : source(k720, times)
    {
        QObject::connect(&source, &CameraSource::failed, [this](const QString& why) { told.push_back(why.toStdString()); });
        QObject::connect(&source, &CameraSource::unplugged, [this](const QString& why) { told.push_back(why.toStdString()); });
        webcam.Show("100% Red");
        // The camera of the last test can still be on.
        CHECK(Within(kBusy, [&] { return source.List().size() == 1 && !webcam.On(); }));
        CHECK_EQ(source.List()[0].name.toStdString(), std::string(Webcam::kName));
    }
    void Choose() { source.Choose(source.List().at(0).serial, nullptr); }
    void Expect(int b, int g, int r, int line)
    {
        std::string got = "no picture";
        if (!Within(kBusy, [&] {
                const auto image = source.Newest();
                if (!image) return false;
                const uint8_t* const p = &image->bgra[(size_t(image->size.height / 2) * image->size.width + image->size.width / 2) * 4];
                got = std::to_string(p[0]) + " " + std::to_string(p[1]) + " " + std::to_string(p[2]);
                return std::abs(p[0] - b) <= 6 && std::abs(p[1] - g) <= 6 && std::abs(p[2] - r) <= 6;
            }))
            check::Fail(__FILE__, line, "the middle is " + got);
    }

    Webcam webcam;
    CameraSource source;
    std::vector<std::string> told;
};
}

TEST(it_is_shown_in_its_colours_30_times_a_second)
{
    Watcher w;
    w.source.SetNeeded(true);
    const auto start = Clock::now();
    w.Choose();
    w.Expect(0, 0, 255, __LINE__);
    std::printf("      first picture after %lld ms\n",
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count()));
    CHECK(w.webcam.On());
    CHECK_EQ(w.webcam.Format(), std::string("1280x720"));
    CHECK(check::OneOfThree([&] {
        int pictures = 0;
        auto last = w.source.Newest();
        Within(3s, [&] {
            const auto now = w.source.Newest();
            pictures += now != last;
            last = now;
            return false;
        });
        std::printf("      %d pictures in 3 s\n", pictures);
        return pictures >= 85 && pictures <= 95;
    }));
    w.webcam.Show("100% Green");
    w.Expect(0, 255, 0, __LINE__);
    w.webcam.Show("100% Blue");
    w.Expect(255, 0, 0, __LINE__);
    CHECK(w.told.empty());
}

TEST(another_size_takes_another_format)
{
    Watcher w;
    w.source.SetNeeded(true);
    w.Choose();
    w.Expect(0, 0, 255, __LINE__);
    for (const Size size : { k1080, k720 }) {
        w.source.SetSize(size);
        CHECK(Within(kBusy, [&] {
            CHECK(w.source.Newest() != nullptr); // The last picture stays meanwhile.
            return w.source.Newest()->size == size;
        }));
        w.Expect(0, 0, 255, __LINE__);
    }
    CHECK(w.told.empty());
}

TEST(it_is_off_3_seconds_after_the_last_reader)
{
    Watcher w;
    w.Choose();
    Within(500ms, [] { return false; });
    CHECK(!w.webcam.On());
    for (int i = 0; i < 2; ++i) {
        w.source.SetNeeded(true);
        w.Expect(0, 0, 255, __LINE__);
        const auto last = Clock::now();
        w.source.SetNeeded(false);
        CHECK(Within(kBusy, [&] { return !w.webcam.On(); }));
        const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - last);
        std::printf("      off after %lld ms\n", static_cast<long long>(took.count()));
        CHECK(took < 3s);
    }
}

// Switching off takes a moment, and an app can come at any point of it.
TEST(an_app_that_comes_while_it_is_switched_off_gets_its_picture)
{
    Watcher w({ .linger = 1ms });
    w.source.SetNeeded(true);
    w.Choose();
    w.Expect(0, 0, 255, __LINE__);
    for (int i = 0; i < 40; ++i) {
        w.source.SetNeeded(false);
        Within(std::chrono::milliseconds(i % 20 * 3), [] { return false; });
        w.source.SetNeeded(true);
        w.Expect(0, 0, 255, __LINE__);
    }
    CHECK(w.told.empty());
}

TEST(unplugged_while_it_is_on_is_said_to_be_that)
{
    Watcher w;
    w.source.SetNeeded(true);
    w.Choose();
    w.Expect(0, 0, 255, __LINE__);
    w.webcam.Unplug();
    CHECK(Within(kBusy, [&] { return !w.told.empty(); }));
    CHECK_EQ(w.told[0], std::string("The camera was unplugged. Choose another source."));
    CHECK(!w.source.Newest());
    w.webcam.Plug();
    CHECK(Within(kBusy, [&] { return w.source.List().size() == 1; }));
    CHECK(Within(kBusy, [&] { return !w.webcam.On(); })); // PipeWire asks it for its formats.
    Within(1s, [] { return false; });
    CHECK(!w.webcam.On()); // It does not come back by itself,
    w.webcam.Show("100% Red");
    w.Choose();
    w.Expect(0, 0, 255, __LINE__); // only when it is chosen.
    CHECK_EQ(w.told.size(), size_t(1));
}

TEST(a_camera_that_another_program_has_gives_no_picture)
{
    Watcher w;
    const int other = w.webcam.Open();
    v4l2_requestbuffers want{};
    want.count = 2, want.type = V4L2_BUF_TYPE_VIDEO_CAPTURE, want.memory = V4L2_MEMORY_MMAP;
    CHECK_EQ(ioctl(other, VIDIOC_REQBUFS, &want), 0);
    w.source.SetNeeded(true);
    w.Choose();
    CHECK(Within(kBusy, [&] { return !w.told.empty(); }));
    CHECK_EQ(w.told[0], std::string("The camera gives no picture. Choose another source."));
    close(other);
    w.source.Retry();
    w.Expect(0, 0, 255, __LINE__);
}

TEST(when_pipewire_starts_anew_the_list_comes_back)
{
    Watcher w;
    w.source.SetNeeded(true);
    w.Choose();
    w.Expect(0, 0, 255, __LINE__);
    CHECK_EQ(std::system("systemctl --user restart pipewire.service wireplumber.service"), 0);
    CHECK(Within(kBusy, [&] { return !w.told.empty(); }));
    CHECK_EQ(w.told[0], std::string("The camera gives no picture. Choose another source."));
    CHECK(!w.source.Newest());
    CHECK(Within(kBusy, [&] { return w.source.List().size() == 1; }));
    w.Choose();
    w.Expect(0, 0, 255, __LINE__);
    CHECK_EQ(w.told.size(), size_t(1));
}

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    return check::RunAll(argc > 1 ? argv[1] : "");
}
