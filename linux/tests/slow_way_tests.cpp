// The app's sender on a way that gets slow: 16 Mbit/s, 32 ms there and back, and 4 Mbit/s for 10 seconds in the
// middle. It sends the busy window of the meter at 1920x1080, and the picture must never be half a second old.
//
// The way is the kernel's own, on 127.0.0.1 and for the port of this test only: `tc` holds every packet back for 16 ms
// and lets no more through than the speed. So the sender's TCP sees what it would see of a slow line, which a program
// that passes the bytes on cannot show: that one takes them at once, and they wait where the sender does not look.
// Needs root with the right to shape the network (NET_ADMIN), as `bun run linux:check` has it.
#include "../../tests/check.h"
#include "../src/sender.h"
#include "busy.h"
#include "composer.h"
#include "h264.h"

#include <QGuiApplication>
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace deskcam;
using namespace deskcam::testing;

namespace {
constexpr Size k1080{ 1920, 1080 };
constexpr int kFast = 16, kSlow = 4;           // Mbit/s
constexpr int kEachWay = 16;                   // ms
constexpr int kBefore = 10, kDuring = 10, kAfter = 10; // Seconds
constexpr int64_t kMostLate = 500;             // ms
constexpr int kSharpAgain = 5;                 // Seconds after the way is fast again.

int64_t Us() // Since 1970, as the squares of the picture count.
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
void Pause(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

bool Run(const std::string& command) { return std::system((command + " > /dev/null 2>&1").c_str()) == 0; }

// The way to one port of this computer, and back from it.
class SlowWay {
public:
    SlowWay(uint16_t port, int mbit, int msEachWay)
    {
        // Packets as a network has them. Those of this interface are as large as 64 KB, and one of them would be most
        // of what the slow way carries in a tenth of a second.
        CHECK(Run("ip link set lo mtu 1500"));
        Run("tc qdisc del dev lo root");
        const std::string to = std::to_string(port);
        CHECK(Run("tc qdisc add dev lo root handle 1: prio bands 2 priomap 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0"));
        CHECK(Run("tc qdisc add dev lo parent 1:2 handle 20: netem delay " + std::to_string(msEachWay) + "ms limit 10000"));
        CHECK(Speed(mbit, "add"));
        for (const char* side : { "dport", "sport" })
            CHECK(Run(std::string("tc filter add dev lo parent 1: protocol ip u32 match ip protocol 6 0xff match ip ") + side + " " + to + " 0xffff flowid 1:2"));
    }
    ~SlowWay()
    {
        Run("tc qdisc del dev lo root");
        Run("ip link set lo mtu 65536");
    }
    // What does not fit waits, for up to a second, and nothing is lost: the sender never has so much on its way. A way
    // that loses packets when it gets slow adds the time that TCP takes to send them again.
    bool Speed(int mbit, const char* how = "change")
    {
        return Run(std::string("tc qdisc ") + how + " dev lo parent 20:1 handle 21: tbf rate " + std::to_string(mbit) + "mbit burst 16k latency 1000ms");
    }
};

// The other machine: it lets this one in, uses the picture at 1920x1080, and keeps every frame with the time it came.
class Other {
public:
    struct Frame {
        int64_t arrived = 0; // Microseconds since 1970.
        Bytes data;
    };

    Other()
    {
        listener_ = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        CHECK(!bind(listener_, reinterpret_cast<const sockaddr*>(&at), sizeof at));
        socklen_t size = sizeof at;
        CHECK(!getsockname(listener_, reinterpret_cast<sockaddr*>(&at), &size));
        port = ntohs(at.sin_port);
        CHECK(!listen(listener_, 4));
        thread_ = std::thread([this] { Serve(); });
    }
    ~Other()
    {
        stop_ = true;
        thread_.join();
        close(listener_);
    }
    std::vector<Frame> Frames()
    {
        const std::lock_guard hold(lock_);
        return frames_;
    }
    size_t Count()
    {
        const std::lock_guard hold(lock_);
        return frames_.size();
    }

    uint16_t port = 0;
    std::atomic<int> connections = 0;
    std::atomic<bool> brokeTheRules = false;

private:
    void Serve()
    {
        std::vector<uint8_t> buffer(64 * 1024);
        while (!stop_) {
            pollfd p{ listener_, POLLIN, 0 };
            if (poll(&p, 1, 10) <= 0) continue;
            const int s = accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC);
            ++connections;
            FeedReader reader(FeedReader::Side::Receiver);
            reader.AllowFrames();
            int64_t pinged = Us();
            while (!stop_) {
                if (Us() > pinged + 2'000'000) { // As a receiver does, so that the sender knows it is there.
                    const Bytes ping = PingMessage();
                    (void)!send(s, ping.data(), ping.size(), MSG_NOSIGNAL);
                    pinged = Us();
                }
                pollfd q{ s, POLLIN, 0 };
                if (poll(&q, 1, 2) <= 0) continue;
                const ssize_t got = recv(s, buffer.data(), buffer.size(), 0);
                if (got <= 0) break;
                const int64_t now = Us();
                try {
                    reader.Append({ buffer.data(), size_t(got) });
                    while (const auto m = reader.Next()) {
                        if (m->type == MessageType::Hello) {
                            Bytes answer = WelcomeMessage();
                            const Bytes camera = CameraMessage(k1080, true);
                            answer.insert(answer.end(), camera.begin(), camera.end());
                            (void)!send(s, answer.data(), answer.size(), MSG_NOSIGNAL);
                        }
                        if (m->type != MessageType::Frame) continue;
                        const std::lock_guard hold(lock_);
                        frames_.push_back({ now, Bytes(m->data.begin(), m->data.end()) });
                    }
                } catch (const ProtocolError&) {
                    brokeTheRules = true;
                    break;
                }
            }
            close(s);
        }
    }

    int listener_ = -1;
    std::atomic<bool> stop_ = false;
    std::mutex lock_;
    std::vector<Frame> frames_;
    std::thread thread_;
};

// The busy window as the app's source would give it: at 1920x1080, as it is at the moment of asking.
class Window : public Pictures {
public:
    // `shift`: see BusyPicture.
    Window(const BusyPicture& busy, int64_t shift) : busy_(busy), shift_(shift) {}
    bool Next(Size size, std::vector<uint8_t>& i420) override
    {
        Drawn(busy_, Us() / 1000, shift_, size, i420);
        return true;
    }
    void Rest() override {}

    static void Drawn(const BusyPicture& busy, int64_t ms, int64_t shift, Size size, std::vector<uint8_t>& i420)
    {
        const QImage image = busy.At(ms, shift);
        Composer composer(size);
        const auto made = composer.Compose({ image.constBits(), uint32_t(image.bytesPerLine()), size });
        i420.assign(made.begin(), made.end());
    }

private:
    const BusyPicture& busy_;
    const int64_t shift_;
};

// How far the brightness of a pixel is from what was drawn, on average. The words are thin lines, so a picture that is
// coarse is far off wherever there is text.
double Blur(const std::vector<uint8_t>& drawn, const std::vector<uint8_t>& shown, Size size)
{
    uint64_t sum = 0;
    const size_t pixels = size_t(size.width) * size.height;
    for (size_t i = 0; i < pixels; ++i) sum += uint64_t(std::abs(int(drawn[i]) - int(shown[i])));
    return double(sum) / double(pixels);
}

struct Seen {
    int64_t arrived = 0, drawn = 0; // ms since 1970
    size_t bytes = 0;
    double blur = 0;
};

template <class T> T Middle(std::vector<T> values)
{
    if (values.empty()) return T{};
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}
}

TEST(on_a_way_that_gets_slow_the_picture_is_never_half_a_second_old_and_soon_sharp_again)
{
    const BusyPicture busy(int(k1080.width), 47653);
    // All of the picture is somewhere else 2.5 seconds from now, and every 5 seconds after that: twice before the slow
    // time, twice in it and twice after it.
    const int64_t shift = 2500 - Us() / 1000 % 5000;
    Other other;
    SlowWay way(other.port, kFast, kEachWay);

    SenderOptions options;
    options.tailscale = [](const QStringList& arguments, const std::atomic<bool>&) -> std::optional<std::string> {
        if (arguments.first() == QStringLiteral("status"))
            return R"({"BackendState":"Running","Self":{"ID":"nHERE","UserID":7},"Peer":{"k":{"ID":"nOTHER","CurAddr":"10.0.0.2:41641","Relay":"fra"}}})";
        return R"({"Node":{"StableID":"nOTHER","User":7,"Addresses":["127.0.0.1/32"],"ComputedName":"other"},"UserProfile":{"ID":7}})";
    };
    options.address = "127.0.0.1";
    options.port = other.port;
    auto sender = std::make_unique<FeedSender>(std::move(options), Peer{ "nOTHER", "other", "100.64.0.2", true }, std::make_unique<Window>(busy, shift), [] {});

    for (int tries = 0; other.Count() < 2; ++tries, Pause(10)) CHECK(tries < 1000);
    const int64_t start = Us() / 1000;
    Pause(kBefore * 1000);
    CHECK(way.Speed(kSlow));
    Pause(kDuring * 1000);
    CHECK(way.Speed(kFast));
    Pause(kAfter * 1000);
    sender = nullptr;
    CHECK_EQ(other.connections.load(), 1); // It never gave up and came again.
    CHECK(!other.brokeTheRules);

    // What came, as the other machine would show it.
    const auto frames = other.Frames();
    H264Decoder decoder(k1080);
    std::vector<Seen> seen;
    std::vector<uint8_t> shown, drawn;
    int unreadable = 0;
    for (const auto& f : frames) {
        if (!decoder.Decode(f.data, shown)) continue;
        const int64_t time = int64_t(TimeShown(shown.data(), k1080.width));
        if (!time) {
            if (f.arrived / 1000 > start) ++unreadable; // The first one is black.
            continue;
        }
        Window::Drawn(busy, time, shift, k1080, drawn);
        seen.push_back({ f.arrived / 1000, time, f.data.size(), Blur(drawn, shown, k1080) });
    }
    CHECK(seen.size() > 30);

    // Second by second.
    const int all = kBefore + kDuring + kAfter;
    struct Second {
        int pictures = 0;
        size_t bytes = 0, largest = 0;
        int64_t late = 0, old = 0;
        std::vector<double> blur;
    };
    std::vector<Second> seconds(size_t(all) + 1);
    int64_t late = 0, old = 0;
    for (size_t i = 0; i < seen.size(); ++i) {
        const auto& f = seen[i];
        if (f.arrived < start) continue;
        auto& s = seconds[size_t(std::min<int64_t>((f.arrived - start) / 1000, all))];
        ++s.pictures, s.bytes += f.bytes, s.largest = std::max(s.largest, f.bytes);
        s.blur.push_back(f.blur);
        s.late = std::max(s.late, f.arrived - f.drawn);
        // Until this one came, the one before was there.
        if (i) s.old = std::max(s.old, f.arrived - seen[i - 1].drawn);
        late = std::max(late, s.late), old = std::max(old, s.old);
    }
    std::printf("      second  pictures  Mbit/s  largest, KB  latest, ms  oldest shown, ms  blur\n");
    for (int i = 0; i < all; ++i) {
        const auto& s = seconds[size_t(i)];
        std::printf("      %4d %s %7d  %6.1f  %11zu  %10lld  %16lld  %4.1f\n", i, i >= kBefore && i < kBefore + kDuring ? "slow" : "    ", s.pictures, double(s.bytes) * 8 / 1e6, s.largest / 1024,
                    static_cast<long long>(s.late), static_cast<long long>(s.old), Middle(s.blur));
    }
    // Sharp again: within 5 seconds after the slow time there is a second in which the picture is as sharp as it
    // usually was before. Not every second is, on any way: every 5 seconds all of the picture is somewhere else, and
    // it is coarse for a moment then.
    std::vector<double> before;
    for (int i = 0; i < kBefore; ++i) before.push_back(Middle(seconds[size_t(i)].blur));
    const double usual = Middle(before);
    double again = 1e9;
    for (int i = kBefore + kDuring; i < kBefore + kDuring + kSharpAgain; ++i)
        if (!seconds[size_t(i)].blur.empty()) again = std::min(again, Middle(seconds[size_t(i)].blur));
    std::printf("      %zu pictures; never more than %lld ms late; the picture shown never older than %lld ms; %d not readable\n", seen.size(),
                static_cast<long long>(late), static_cast<long long>(old), unreadable);
    std::printf("      blur usually %.1f in a second before the slow time, and %.1f within %d seconds after it\n", usual, again, kSharpAgain);
    CHECK(late < kMostLate);
    CHECK(old < kMostLate);
    // A picture whose clock cannot be read is left out above, so the one before it counts as shown for longer.
    CHECK(unreadable * 100 <= int(seen.size()));
    // From one run to the next, the same seconds of this picture differ by a quarter in this number.
    CHECK(again <= usual * 1.5);
}

int main(int argc, char** argv)
{
    // `slow_way_tests --possible` only says whether this computer lets the test make a way slow.
    if (argc > 1 && std::string(argv[1]) == "--possible") {
        const bool possible = Run("tc qdisc add dev lo root handle 1: prio");
        if (possible) Run("tc qdisc del dev lo root");
        return possible ? 0 : 1;
    }
    qputenv("QT_QPA_PLATFORM", "offscreen"); // Only the font is needed, no screen.
    QGuiApplication qt(argc, argv);
    return check::RunAll(argc > 1 ? argv[1] : "");
}
