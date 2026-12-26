// The camera device, read as a call app reads it: with buffers from the kernel. Needs the loaded module, so it
// runs in the virtual machine of `bun run linux:e2e`. The writer is a process of its own, to be killed and to let
// the kernel count what it writes.
#include "../../tests/check.h"
#include "call_app.h"
#include "loopback.h"

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <linux/videodev2.h>
#include <optional>
#include <poll.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace deskcam;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };

uint32_t Kind()
{
    const int fd = open(Camera().c_str(), O_RDWR | O_CLOEXEC);
    v4l2_capability can{};
    const int failed = ioctl(fd, VIDIOC_QUERYCAP, &can);
    close(fd);
    CHECK_EQ(failed, 0);
    return can.device_caps & (V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_VIDEO_OUTPUT);
}

// camera_tool write, in a process of its own.
class Writer {
public:
    explicit Writer(std::string size, bool still = false)
    {
        int in[2], out[2];
        CHECK(!pipe2(in, O_CLOEXEC) && !pipe2(out, O_CLOEXEC));
        posix_spawn_file_actions_t files;
        posix_spawn_file_actions_init(&files);
        posix_spawn_file_actions_adddup2(&files, in[0], 0);
        posix_spawn_file_actions_adddup2(&files, out[1], 1);
        std::string tool = CAMERA_TOOL, write = "write", mode = "still";
        char* args[] = { tool.data(), write.data(), size.data(), still ? mode.data() : nullptr, nullptr };
        const int failed = posix_spawn(&id_, tool.c_str(), &files, nullptr, args, environ);
        posix_spawn_file_actions_destroy(&files);
        close(in[0]), close(out[1]);
        input_ = in[1];
        CHECK_EQ(failed, 0);
        FILE* said = fdopen(out[0], "r");
        char line[64]{};
        const bool any = fgets(line, sizeof line, said);
        fclose(said);
        CHECK(any);
        ready = line;
    }

    ~Writer() { Kill(); }
    Writer(const Writer&) = delete;

    void Kill()
    {
        if (id_ > 0) kill(id_, SIGKILL), waitpid(id_, nullptr, 0);
        id_ = 0;
        if (input_ >= 0) close(input_);
        input_ = -1;
    }

    // As with Quit in the menu.
    void Quit()
    {
        close(input_);
        input_ = -1;
        int status = 0;
        waitpid(id_, &status, 0);
        id_ = 0;
        CHECK_EQ(status, 0);
    }

    // The kernel's own count of the bytes that the process has written, to anything.
    uint64_t Written() const
    {
        std::ifstream io("/proc/" + std::to_string(id_) + "/io");
        for (std::string name; io >> name;) {
            uint64_t count = 0;
            io >> count;
            if (name == "wchar:") return count;
        }
        throw std::runtime_error("no count for the writer");
    }

    std::string ready;

private:
    pid_t id_ = 0;
    int input_ = -1;
};

struct ReadFor {
    int pictures = 0, same = 0;
    double seconds = 0;
    std::chrono::milliseconds longest{ 0 };
};

ReadFor Read(Reader& reader, std::chrono::milliseconds time)
{
    reader.UntilLive();
    ReadFor r;
    auto before = reader.Next();
    CHECK(before);
    const auto start = before->at;
    while (before->at - start < time) {
        const auto seen = reader.Next();
        CHECK(seen && seen->even);
        ++r.pictures;
        r.same += seen->y == before->y;
        r.longest = std::max(r.longest, std::chrono::duration_cast<std::chrono::milliseconds>(seen->at - before->at));
        before = seen;
    }
    r.seconds = std::chrono::duration<double>(before->at - start).count();
    std::printf("      %d pictures in %.2f s, %.2f a second, %d the same as the one before, at most %lld ms apart\n",
                r.pictures, r.seconds, r.pictures / r.seconds, r.same, static_cast<long long>(r.longest.count()));
    return r;
}
}

TEST(call_apps_see_a_camera_only_while_deskcam_holds_it)
{
    CHECK_EQ(Kind(), uint32_t(V4L2_CAP_VIDEO_OUTPUT));
    Writer writer("1280x720");
    CHECK_EQ(writer.ready, std::string("ready 1280x720\n"));
    CHECK_EQ(Kind(), uint32_t(V4L2_CAP_VIDEO_CAPTURE));
    writer.Quit();
    CHECK_EQ(Kind(), uint32_t(V4L2_CAP_VIDEO_OUTPUT));
}

TEST(the_camera_says_its_size_colours_and_rate)
{
    for (const auto size : { k720, k1080 }) {
        std::string problem;
        const auto camera = Loopback::Open(Camera(), size, problem);
        CHECK(camera);
        Reader app;
        CHECK_EQ(app.Format().width, size.width);
        CHECK_EQ(app.Format().height, size.height);
        CHECK_EQ(app.Format().pixelformat, uint32_t(V4L2_PIX_FMT_YUV420));
        CHECK_EQ(app.Format().colorspace, uint32_t(V4L2_COLORSPACE_REC709));
        const int fd = open(Camera().c_str(), O_RDWR | O_CLOEXEC);
        v4l2_streamparm rate{};
        rate.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        const int failed = ioctl(fd, VIDIOC_G_PARM, &rate);
        close(fd);
        CHECK_EQ(failed, 0);
        CHECK_EQ(rate.parm.capture.timeperframe.numerator, 1u);
        CHECK_EQ(rate.parm.capture.timeperframe.denominator, 30u);
    }
}

TEST(the_first_picture_is_black)
{
    std::string problem;
    const auto camera = Loopback::Open(Camera(), k720, problem);
    CHECK(camera);
    Reader app;
    const auto seen = app.Next();
    CHECK(seen && seen->Black());
}

TEST(an_app_reads_30_pictures_a_second)
{
    for (const auto size : { "1280x720", "1920x1080" }) {
        Writer writer(size);
        Reader app;
        CHECK(check::OneOfThree([&] {
            const auto r = Read(app, 5s);
            return r.pictures / r.seconds > 29.5 && r.pictures / r.seconds < 30.5 && r.same <= 1;
        }));
    }
}

TEST(an_app_gets_the_live_picture_from_its_first_moment)
{
    Writer writer("1280x720");
    for (const auto idle : { 100ms, 1500ms }) { // Shorter and longer than the time after which the module shows black.
        std::this_thread::sleep_for(idle);
        const auto start = Clock::now();
        Reader app;
        app.UntilLive();
        const auto live = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
        int pictures = 0;
        while (Clock::now() - start < 1s) pictures += app.Next().has_value();
        std::printf("      live after %lld ms, then %d pictures in the rest of the second\n",
                    static_cast<long long>(live.count()), pictures);
        CHECK(live < 200ms);
        CHECK(pictures >= 24);
    }
}

TEST(a_still_picture_is_written_as_often)
{
    Writer writer("1280x720", true);
    Reader app;
    CHECK(check::OneOfThree([&] {
        const auto r = Read(app, 2s);
        CHECK_EQ(r.same, r.pictures);
        return r.pictures / r.seconds > 29 && r.pictures / r.seconds < 31;
    }));
}

TEST(killing_the_writer_turns_the_picture_black)
{
    for (const auto size : { "1280x720", "1920x1080" }) {
        Writer writer(size);
        Reader app;
        app.UntilLive();
        const auto killed = Clock::now();
        writer.Kill();
        const auto after = app.UntilBlack(killed);
        std::printf("      black %lld ms after the kill\n", static_cast<long long>(after.count()));
        CHECK(after < 1500ms);
        for (int i = 0; i < 3; ++i) { // And it stays so.
            const auto seen = app.Next();
            CHECK(seen && seen->Black());
        }
    }
}

TEST(nobody_reads_and_nothing_is_written)
{
    constexpr uint64_t picture = 1280 * 720 * 3 / 2;
    Writer writer("1280x720");
    const auto quiet = [&] {
        std::this_thread::sleep_for(500ms);
        const auto before = writer.Written();
        std::this_thread::sleep_for(3s);
        CHECK_EQ(writer.Written() - before, uint64_t(0));
    };
    quiet();
    {
        Reader app;
        app.UntilLive();
        const auto before = writer.Written();
        std::this_thread::sleep_for(1s);
        const auto written = writer.Written() - before;
        CHECK(written >= 28 * picture && written <= 32 * picture);
    }
    quiet();
}

TEST(a_killed_app_no_longer_counts_as_reading)
{
    std::string problem;
    const auto camera = Loopback::Open(Camera(), k720, problem);
    CHECK(camera);
    CHECK(!camera->InUse());
    int ready[2];
    CHECK(!pipe(ready));
    const pid_t app = fork();
    if (app == 0) {
        try {
            Reader reader;
            if (write(ready[1], "r", 1) == 1) pause();
        } catch (...) {
        }
        _exit(1);
    }
    char c = 0;
    close(ready[1]);
    const bool reads = read(ready[0], &c, 1) == 1;
    close(ready[0]);
    const bool during = camera->Wait(1s);
    kill(app, SIGKILL);
    waitpid(app, nullptr, 0);
    const auto start = Clock::now();
    const bool after = camera->Wait(1s);
    CHECK(reads && during && !after);
    CHECK(Clock::now() - start < 500ms);
}

TEST(a_second_app_is_refused)
{
    Writer writer("1280x720");
    Reader app;
    bool refused = false;
    try {
        Reader second;
    } catch (const std::exception&) {
        refused = true;
    }
    CHECK(refused);
    app.UntilLive();
}

TEST(the_size_changes_only_while_nobody_reads)
{
    std::string problem;
    const auto camera = Loopback::Open(Camera(), k720, problem);
    CHECK(camera);
    {
        Reader app;
        CHECK(!camera->Resize(k1080, problem));
        CHECK(camera->Size() == k720);
        const std::vector<uint8_t> grey(1280 * 720 * 3 / 2, 128);
        CHECK(camera->Write(grey)); // The camera goes on as before.
        app.UntilLive();
    }
    CHECK(camera->Resize(k1080, problem));
    CHECK(camera->Size() == k1080);
    Reader app;
    CHECK_EQ(app.Format().width, 1920u);
    CHECK(app.Next()->Black());
    CHECK(app.UntilBlack(Clock::now()) < 1500ms); // The black picture for a crash has the new size too.
}

TEST(quitting_leaves_black_at_once)
{
    Writer writer("1280x720");
    Reader app;
    app.UntilLive();
    const auto quit = Clock::now();
    writer.Quit();
    CHECK(app.UntilBlack(quit) < 500ms);
}

TEST(after_a_crash_deskcam_goes_on_for_an_app_that_still_reads)
{
    Writer first("1280x720");
    Reader app;
    app.UntilLive();
    first.Kill();
    app.UntilBlack(Clock::now());
    Writer second("1920x1080");
    CHECK_EQ(second.ready, std::string("ready 1280x720\n")); // The app has the old size, so it stays.
    app.UntilLive();
}

TEST(a_second_writer_is_told_that_the_camera_is_taken)
{
    std::string problem;
    const auto camera = Loopback::Open(Camera(), k720, problem);
    CHECK(camera);
    CHECK(!Loopback::Open(Camera(), k720, problem));
    CHECK_EQ(problem, std::string("Another program uses the DeskCam camera."));
}

int main(int argc, char** argv) { return check::RunAll(argc > 1 ? argv[1] : ""); }
