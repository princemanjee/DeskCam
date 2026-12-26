// The app's encoder and sender, against connections on 127.0.0.1, with a stand-in for Tailscale. As tests/sender_tests.cpp
// for Windows. Needs no screen, no camera and no message bus.
#include "../../tests/check.h"
#include "../src/sender.h"
#include "composer.h"
#include "h264.h"
#include "receiver.h"
#include "sender.h" // The test sender beside this file, for its drawing.

#include <QCoreApplication>
#include <QSettings>
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace deskcam;
using namespace deskcam::testing;
using namespace std::chrono_literals;

namespace {
const fs::path kSamples = DESKCAM_SAMPLES;
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };

void Pause(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// How soon something happens depends on what else the computer does, so this only ends a test that hangs. The tests that
// promise a speed measure it themselves.
constexpr int64_t kBusy = 30'000;

bool WaitFor(const std::function<bool()>& ready, int64_t ms = kBusy)
{
    for (const auto end = Milliseconds() + ms; Milliseconds() < end; Pause(5))
        if (ready()) return true;
    return ready();
}

int64_t Us()
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double Ms()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Pages of small text, every one another: hard to encode, so the encoder uses all it may have.
std::vector<std::vector<uint8_t>> TextPages(Size size)
{
    std::vector<std::vector<uint8_t>> pages;
    for (unsigned page = 0; page < 5; ++page) {
        auto& picture = pages.emplace_back(BlackI420(size));
        std::fill_n(picture.begin(), size_t(size.width) * size.height, uint8_t(235));
        std::srand(page + 1); // 0 and 1 give the same.
        for (uint32_t y = 20; y + 40 < size.height; y += 18)
            for (uint32_t x = 20; x + 40 < size.width; x += 9) {
                const int letter = std::rand(); // 3 x 5 dots of 2 pixels.
                for (uint32_t dot = 0; dot < 15; ++dot)
                    for (uint32_t i = 0; i < 4 && (letter >> dot & 1); ++i)
                        picture[size_t(y + dot / 3 * 2 + i / 2) * size.width + x + dot % 3 * 2 + i % 2] = 30;
            }
    }
    return pages;
}

// How many pixels are far from what was drawn. One picture too late, or smeared, it would be thousands.
int FarOff(const std::vector<uint8_t>& drawn, const std::vector<uint8_t>& shown, int most = 60)
{
    CHECK_EQ(shown.size(), drawn.size());
    int far_off = 0;
    for (size_t i = 0; i < drawn.size(); i += 7) far_off += std::abs(drawn[i] - shown[i]) > most;
    return far_off;
}

std::string Load(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    CHECK(in);
    return { std::istreambuf_iterator<char>(in), {} };
}

Bytes Join(std::initializer_list<Bytes> parts)
{
    Bytes all;
    for (const auto& p : parts) all.insert(all.end(), p.begin(), p.end());
    return all;
}

// A receiver that does as it is told. It checks what comes with the app's reader.
class Script {
    template <class F> auto With(F&& f) const
    {
        const std::lock_guard hold(lock_);
        return f();
    }

public:
    // `answer` is written when HELLO came. A small receiveBuffer keeps the network from hiding what waits.
    explicit Script(Bytes answer, int receiveBuffer = 0) : answer_(std::move(answer))
    {
        listener_ = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (receiveBuffer) setsockopt(listener_, SOL_SOCKET, SO_RCVBUF, &receiveBuffer, sizeof receiveBuffer);
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        CHECK(!bind(listener_, reinterpret_cast<const sockaddr*>(&at), sizeof at));
        socklen_t size = sizeof at;
        CHECK(!getsockname(listener_, reinterpret_cast<sockaddr*>(&at), &size));
        port = ntohs(at.sin_port);
        CHECK(!listen(listener_, 4));
        thread_ = std::thread([this] { Run(); });
    }
    ~Script()
    {
        stop_ = true;
        thread_.join();
        close(listener_);
    }

    struct Got {
        int64_t time = 0, arrived = 0; // Microseconds, the same clock.
        Size size;
        bool key = false;
        size_t bytes = 0;
        Bytes data; // Only when `keeps` is set.
    };
    std::vector<Got> Frames() const { return With([&] { return frames_; }); }
    bool WaitForMoreThan(size_t frames) const { return WaitFor([&] { return Frames().size() > frames; }); }
    // Until all that was sent has been read: no picture for 300 ms.
    bool WaitUntilQuiet() const
    {
        size_t count = Frames().size();
        int64_t since = Milliseconds();
        return WaitFor([&] {
            if (const size_t now = Frames().size(); now != count) count = now, since = Milliseconds();
            return Milliseconds() >= since + 300;
        });
    }
    // One word for each message or event, in order.
    std::vector<std::string> Events() const { return With([&] { return events_; }); }
    int Count(const std::string& event) const
    {
        const auto all = Events();
        return int(std::count(all.begin(), all.end(), event));
    }
    bool Saw(const std::string& event) const { return Count(event) > 0; }
    void Send(const Bytes& bytes) { With([&] { toSend_.insert(toSend_.end(), bytes.begin(), bytes.end()); return 0; }); }
    void Drop() { drop_ = true; } // Without a word, as when a machine dies.

    std::atomic<bool> reads = true;
    std::atomic<int> bytesPerSecond = 0; // 0: as fast as it goes.
    std::atomic<bool> keeps = false;     // The frames themselves, for a test that decodes them.
    uint16_t port = 0;

private:
    void Event(std::string what) { With([&] { events_.push_back(std::move(what)); return 0; }); }
    static void Write(int s, const Bytes& bytes) { (void)!send(s, bytes.data(), bytes.size(), MSG_NOSIGNAL); }

    void Run()
    {
        while (!stop_) {
            pollfd p{ listener_, POLLIN, 0 };
            if (poll(&p, 1, 10) <= 0) continue;
            const int s = accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC);
            Event("connected");
            Serve(s);
            close(s);
            Event("ended");
        }
    }
    void Serve(int s)
    {
        FeedReader reader(FeedReader::Side::Receiver);
        reader.AllowFrames();
        std::vector<uint8_t> buffer(16 * 1024);
        double allowance = 0, last = Ms();
        for (drop_ = false; !stop_ && !drop_;) {
            Bytes out;
            With([&] { out.swap(toSend_); return 0; });
            if (!out.empty()) Write(s, out);
            if (!reads) {
                Pause(2);
                continue;
            }
            size_t most = buffer.size();
            if (bytesPerSecond) {
                const double now = Ms();
                allowance = std::min(allowance + (now - last) * bytesPerSecond / 1000, 4096.0);
                last = now;
                if (allowance < 512) {
                    Pause(1);
                    continue;
                }
                most = std::min(most, size_t(allowance));
            }
            pollfd p{ s, POLLIN, 0 };
            if (poll(&p, 1, 2) <= 0) continue;
            const ssize_t got = recv(s, buffer.data(), most, 0);
            if (got <= 0) return;
            allowance -= double(got);
            try {
                reader.Append({ buffer.data(), size_t(got) });
                while (const auto m = reader.Next()) {
                    if (m->type == MessageType::Hello) {
                        Event("hello");
                        Write(s, answer_);
                    }
                    if (m->type == MessageType::Ping) Event("ping");
                    if (m->type == MessageType::Close) Event("close " + std::to_string(m->reason));
                    if (m->type == MessageType::Frame) With([&] { frames_.push_back({ int64_t(m->time), Us(), m->size, m->flag, m->data.size(), keeps ? Bytes(m->data.begin(), m->data.end()) : Bytes() }); return 0; });
                }
            } catch (const ProtocolError& e) {
                Event(std::string("error ") + e.what());
                return;
            }
        }
    }

    const Bytes answer_;
    int listener_ = -1;
    std::atomic<bool> stop_ = false, drop_ = false;
    mutable std::mutex lock_;
    std::vector<Got> frames_;
    std::vector<std::string> events_;
    Bytes toSend_;
    std::thread thread_;
};

// What the tailscale command says. A test can change it while the sender runs.
struct Tailnet {
    std::string id = "nOTHER", user = "7", state = "Running", curAddr = "10.0.0.2:41641";
    std::mutex lock;

    std::optional<std::string> Answer(const QStringList& arguments)
    {
        const std::lock_guard hold(lock);
        const std::string question = arguments.join(QLatin1Char(' ')).toStdString();
        if (question == "status --json")
            return R"({"BackendState":")" + state + R"(","Self":{"ID":"nHERE","UserID":7},"Peer":{"k":{"ID":"nOTHER","CurAddr":")" + curAddr
                + R"(","Relay":"fra"}}})";
        if (!question.starts_with("whois --json --proto tcp 127.0.0.1:")) return std::nullopt;
        return R"({"Node":{"StableID":")" + id + R"(","User":)" + user
            + R"(,"Addresses":["127.0.0.1/32"],"ComputedName":"other"},"UserProfile":{"ID":)" + user + "}}";
    }
};

using Draw = std::function<bool(Size, std::vector<uint8_t>&)>;
using State = SenderStatus::State;

// A sender as the app has it, with a picture that a test draws.
struct Computer {
    explicit Computer(uint16_t port, Draw draw = {}, std::function<void(SenderOptions&)> change = {})
    {
        struct Drawn : Pictures {
            Computer& here;
            Draw draw;
            Drawn(Computer& h, Draw d) : here(h), draw(std::move(d)) {}
            bool Next(Size size, std::vector<uint8_t>& i420) override
            {
                ++here.asked;
                return draw(size, i420);
            }
            void Rest() override { ++here.rests; }
        };
        if (!draw) draw = [n = uint64_t(0)](Size size, std::vector<uint8_t>& i420) mutable { i420 = Drawing(size, n++); return true; };
        SenderOptions options;
        options.tailscale = [this](const QStringList& arguments, const std::atomic<bool>&) { return tailnet.Answer(arguments); };
        options.address = "127.0.0.1";
        options.port = port;
        options.retry = { 50 };
        if (change) change(options);
        sender = std::make_unique<FeedSender>(std::move(options), Peer{ "nOTHER", "other", "100.64.0.2", true },
            std::make_unique<Drawn>(*this, std::move(draw)), [this] { ++changes; });
    }
    bool Is(State s) const { return sender->Status().state == s; }
    std::string Line() const { return StatusLine(sender->Status()).toStdString(); }
    // Waits until it gave up, or tries again, and says why.
    std::string End(State state = State::Off)
    {
        if (!WaitFor([&] { return Is(state); })) return "still: " + Line();
        return sender->Status().reason.toStdString();
    }

    Tailnet tailnet;
    std::atomic<int> asked = 0, rests = 0, changes = 0;
    std::unique_ptr<FeedSender> sender; // Last: it uses the rest.
};

const Bytes kWelcome = WelcomeMessage();
const Bytes kUse = Join({ WelcomeMessage(), CameraMessage(k720, true) });
}

// Encoder

TEST(the_encoder_gives_every_picture_at_once_and_as_it_was_drawn)
{
    for (const Size size : { k720, k1080 }) {
        const double begin = Ms();
        H264Encoder encoder(size, size == k720 ? 6'000'000 : 10'000'000);
        const double ready = Ms();
        H264Decoder decoder(size);
        std::vector<uint8_t> i420;
        double worst = 0, all = 0;
        for (uint64_t frame = 0; frame < 90; ++frame) {
            const auto drawn = Drawing(size, frame);
            bool key = frame == 0 || frame == 20;
            const bool wanted = key;
            const double before = Ms();
            const Bytes data = encoder.Encode(drawn, 1'000'000'000'000 + frame * 33'333, key);
            const double took = Ms() - before;
            all += took, worst = std::max(worst, took);
            CHECK_EQ(key, wanted);         // None that was not asked for.
            CheckPicture(data, key, size); // As the other side does it, or this throws.
            CHECK(decoder.Decode(data, i420));
            if (const int off = FarOff(drawn, i420); off > 200)
                check::Fail(__FILE__, __LINE__, "frame " + std::to_string(frame) + ": " + std::to_string(off) + " pixels are far off");
        }
        std::printf("      %ux%u: ready in %.0f ms, %.1f ms a picture, worst %.1f\n", size.width, size.height, ready - begin, all / 90, worst);
    }
}

TEST(the_encoder_keeps_to_its_bit_rate_and_follows_a_new_one)
{
    const auto pages = TextPages(k720);
    H264Encoder encoder(k720, 6'000'000);
    H264Decoder decoder(k720);
    std::vector<uint8_t> i420;
    uint64_t frame = 0;
    // So many rows are another text in every picture, as when something plays in a window. OpenH264 has a limit to how
    // coarse it gets, so the slower rate gets fewer of them. Whole new pages are for the test with a slow network.
    const auto bits = [&](int seconds, int rows) {
        size_t bytes = 0;
        for (int i = 0; i < seconds * 30; ++i, ++frame) {
            bool key = frame == 0;
            auto picture = pages[0];
            const auto& other = pages[1 + frame % 4];
            const auto from = ptrdiff_t(k720.width) * 270, to = from + ptrdiff_t(k720.width) * rows;
            std::copy(other.begin() + from, other.begin() + to, picture.begin() + from);
            const Bytes data = encoder.Encode(picture, frame * 33'333, key);
            bytes += data.size();
            CHECK_EQ(key, frame == 0);
            CHECK(decoder.Decode(data, i420));
        }
        return double(bytes) * 8 / seconds;
    };
    bits(1, 90);
    const double fast = bits(3, 90);
    bits(1, 36);
    const double few = bits(3, 36);
    encoder.SetBitRate(1'500'000);
    bits(1, 36);
    const double slow = bits(3, 36);
    std::printf("      %.1f Mbit/s of 6; %.1f for less, which is %.1f when it may have 1.5\n", fast / 1e6, few / 1e6, slow / 1e6);
    CHECK(fast > 4'500'000 && fast < 7'500'000);
    CHECK(few > 2'500'000);
    CHECK(slow > 1'000'000 && slow < 2'000'000);
}

TEST(a_still_page_of_text_gets_sharp_within_a_second)
{
    for (const Size size : { k720, k1080 }) {
        const auto pages = TextPages(size);
        H264Encoder encoder(size, size == k720 ? 6'000'000 : 10'000'000);
        H264Decoder decoder(size);
        std::vector<uint8_t> i420;
        double first = 0, last = 0; // How far the brightness is off, on average.
        for (uint64_t frame = 0; frame < 30; ++frame) {
            bool key = frame == 0;
            CHECK(decoder.Decode(encoder.Encode(pages[0], frame * 33'333, key), i420));
            const size_t pixels = size_t(size.width) * size.height;
            uint64_t sum = 0;
            for (size_t i = 0; i < pixels; ++i) sum += uint64_t(std::abs(pages[0][i] - i420[i]));
            last = double(sum) / double(pixels);
            if (!frame) first = last;
        }
        std::printf("      height %u: off by %.2f at first, %.2f after a second\n", size.height, first, last);
        CHECK(last < 0.7 && last < first / 2);
    }
}

TEST(the_encoder_refuses_a_picture_of_another_size)
{
    H264Encoder encoder(k720, 6'000'000);
    bool key = true, thrown = false;
    try {
        encoder.Encode(std::vector<uint8_t>(100), 1, key);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    CHECK(thrown);
}

// Consent and identity

TEST(a_stranger_gets_not_one_byte)
{
    struct Case { const char* id; const char* user; const char* state; const char* why; };
    for (const Case& c : { Case{ "nOTHER", "8", "Running", "other is not one of your own machines." },
             Case{ "nSOMEBODY", "7", "Running", "Tailscale does not know who answered as other." },
             Case{ "nHERE", "7", "Running", "That is this computer itself." }, Case{ "nOTHER", "7", "Stopped", "Tailscale is not running." } }) {
        Script script(kUse);
        Computer here(script.port, {}, [&](SenderOptions& o) {
            o.tailscale = [c](const QStringList& arguments, const std::atomic<bool>&) {
                Tailnet t;
                t.id = c.id, t.user = c.user, t.state = c.state;
                return t.Answer(arguments);
            };
        });
        CHECK_EQ(here.End(), c.why);
        CHECK(WaitFor([&] { return script.Saw("ended"); }));
        CHECK_EQ(script.Events().size(), size_t(2)); // Connected, ended.
    }
}

TEST(a_machine_that_is_no_longer_mine_is_left)
{
    Script script(kUse);
    Computer here(script.port, {}, [](SenderOptions& o) { o.firstRecheck = o.recheck = 100; });
    CHECK(script.WaitForMoreThan(10));
    CHECK(here.Is(State::Connected)); // It was checked again and is still mine.
    {
        const std::lock_guard hold(here.tailnet.lock);
        here.tailnet.user = "8";
    }
    CHECK_EQ(here.End(), "other is not one of your own machines.");
    CHECK(WaitFor([&] { return script.Saw("ended"); }));
    Pause(200);
    CHECK_EQ(script.Count("connected"), 1);
}

TEST(tailscale_that_stops_for_a_while_is_tried_again)
{
    Script script(kUse);
    Computer here(script.port, {}, [](SenderOptions& o) { o.firstRecheck = o.recheck = 100; o.retry = { 200 }; });
    const auto set = [&](const char* state) {
        const std::lock_guard hold(here.tailnet.lock);
        here.tailnet.state = state;
    };
    CHECK(script.WaitForMoreThan(5));
    set("Stopped");
    CHECK_EQ(here.End(State::Retrying), "Tailscale is not running.");
    set("Running");
    CHECK(WaitFor([&] { return here.Is(State::Connected); }));
}

TEST(nobody_there_the_first_time_is_final)
{
    uint16_t port = 0;
    { port = Script(kUse).port; }
    Computer here(port);
    CHECK_EQ(here.End(), "other refused, is off or does not have Receive on.");
    CHECK_EQ(here.Line(), "Not sending: other refused, is off or does not have Receive on.");
}

TEST(no_answer_to_hello_ends_it)
{
    Script script({});
    Computer here(script.port, {}, [](SenderOptions& o) { o.answer = 400; });
    CHECK_EQ(here.End(), "other refused, is off or does not have Receive on.");
    CHECK(WaitFor([&] { return script.Saw("close 7"); }));
}

// What the other side says

TEST(every_reason_has_its_words_and_only_some_are_tried_again)
{
    struct Case { int reason; const char* why; bool again; };
    for (const Case& c : { Case{ 1, "other switched Receive off.", false }, Case{ 2, "other has another version of DeskCam.", false },
             Case{ 3, "other does not allow this computer to send.", false }, Case{ 4, "Nobody answered the question on other.", false },
             Case{ 5, "other already gets a picture from another machine.", false }, Case{ 6, "other did not understand this computer.", false },
             Case{ 7, "The connection to other was lost.", true }, Case{ 8, "other could not show the picture.", false },
             Case{ 9, "other went to sleep.", true }, Case{ 77, "other closed the connection (reason 77).", false } }) {
        Script script(Join({ kWelcome, CloseMessage(CloseReason(c.reason)) }));
        Computer here(script.port, {}, [](SenderOptions& o) { o.retry = { 400 }; });
        CHECK_EQ(here.End(c.again ? State::Retrying : State::Off), c.why);
        Pause(50);
        CHECK_EQ(script.Count("connected"), 1);
        if (c.again) CHECK(WaitFor([&] { return script.Count("connected") > 1; }));
    }
}

TEST(every_sample_for_a_sender_ends_as_the_protocol_asks)
{
    int count = 0;
    for (const char* quality : { "good", "bad" })
        for (const auto& entry : fs::directory_iterator(kSamples / "to-sender" / quality)) {
            if (entry.path().extension() != ".bin") continue;
            const std::string bytes = Load(entry.path());
            auto beside = entry.path();
            const std::string text = Load(beside.replace_extension(".txt"));
            const std::string last = text.substr(text.rfind('\n', text.size() - 2) + 1);
            const auto name = entry.path().filename().string();
            const auto fail = [&](const std::string& what) { check::Fail(__FILE__, __LINE__, name + ": " + what); };

            Script script({ bytes.begin(), bytes.end() });
            Computer here(script.port, {}, [](SenderOptions& o) { o.retry = { 5000 }; });
            if (last.starts_with("error cut-short") || last == "end\n") {
                // Whole or not, the connection ends there.
                if (!WaitFor([&] { return script.Saw("hello"); })) fail("no HELLO");
                Pause(150);
                script.Drop();
                const bool welcome = text.find("welcome") != text.npos;
                const std::string why = here.End(welcome ? State::Retrying : State::Off);
                if (why != (welcome ? "The connection to other was lost." : "other refused, is off or does not have Receive on.")) fail(why);
            } else if (last.starts_with("error")) {
                const bool version = last == "error version\n";
                const std::string why = here.End();
                if (why.find(version ? "another version" : last.substr(6, last.size() - 7)) == why.npos) fail(why);
                if (!WaitFor([&] { return script.Saw(version ? "close 2" : "close 6"); })) fail("not closed with the reason");
            } else {
                if (!last.starts_with("close reason=")) fail(last);
                if (!WaitFor([&] { return here.Is(State::Off) || here.Is(State::Retrying); })) fail(here.Line());
                Pause(20);
                for (const auto& e : script.Events())
                    if (e.starts_with("close")) fail("a CLOSE was answered");
            }
            ++count;
        }
    std::printf("      %d samples\n", count);
    CHECK(count >= 20);
}

// The connection

TEST(a_lost_connection_comes_back_by_itself)
{
    Script script(kUse);
    Computer here(script.port, {}, [](SenderOptions& o) { o.retry = { 200 }; });
    CHECK(script.WaitForMoreThan(5));
    CHECK_EQ(here.Line(), "Sending to other (direct)");
    script.Drop();
    CHECK_EQ(here.End(State::Retrying), "The connection to other was lost.");
    CHECK_EQ(here.Line(), "Sending to other: The connection to other was lost. Trying again...");
    const auto before = script.Frames().size();
    CHECK(script.WaitForMoreThan(before + 5));
    CHECK(script.Frames()[before].key);
    CHECK(here.Is(State::Connected));
}

// Nobody is there any more: refused at once, so what passes between the attempts is only the wait.
TEST(it_tries_again_after_1_2_4_8_16_and_then_every_30_seconds)
{
    const SenderOptions real;
    CHECK(real.retry == (std::vector<int64_t>{ 1'000, 2'000, 4'000, 8'000, 16'000, 30'000 }));

    CHECK(check::OneOfThree([&] {
        std::vector<int64_t> asked; // It asks who is there once for each connection.
        std::mutex lock;
        auto script = std::make_unique<Script>(Join({ kWelcome, CloseMessage(CloseReason::Sleep) })); // Before it ever sends a CAMERA.
        Computer here(script->port, {}, [&](SenderOptions& o) {
            o.retry = { 100, 200, 400 };
            o.tailscale = [&, ask = o.tailscale](const QStringList& arguments, const std::atomic<bool>& cancel) {
                if (arguments.first() == QStringLiteral("whois")) {
                    const std::lock_guard hold(lock);
                    asked.push_back(Milliseconds());
                    const std::lock_guard change(here.tailnet.lock);
                    here.tailnet.state = "Stopped"; // From the second on it is not let in.
                }
                return ask(arguments, cancel);
            };
        });
        const auto times = [&] {
            const std::lock_guard hold(lock);
            return asked;
        };
        CHECK(WaitFor([&] { return times().size() >= 6; }));
        const auto t = times();
        const int64_t want[]{ 100, 200, 400, 400, 400 };
        int64_t late = 0;
        for (size_t i = 0; i < 5; ++i) {
            const int64_t after = t[i + 1] - t[i];
            if (after < want[i] - 5) check::Fail(__FILE__, __LINE__, "attempt " + std::to_string(i + 2) + " after " + std::to_string(after) + " ms");
            late = std::max(late, after - want[i]);
        }
        std::printf("      at most %lld ms late\n", static_cast<long long>(late));
        return late <= 450; // It looks at the clock 4 times a second.
    }));
}

TEST(silence_ends_it_and_it_tries_again)
{
    Script script(Join({ kWelcome, CameraMessage(k720, false) }));
    Computer here(script.port, {}, [](SenderOptions& o) { o.silence = 700; o.ping = 100; });
    CHECK(WaitFor([&] { return script.Saw("close 7"); }));
    CHECK(script.Count("ping") >= 3); // It said that it was here.
    CHECK(WaitFor([&] { return script.Count("connected") > 1; }));
}

TEST(sleep_closes_and_waking_connects_again)
{
    Script script(kUse);
    Computer here(script.port);
    CHECK(script.WaitForMoreThan(5));
    here.sender->Sleep();
    CHECK(WaitFor([&] { return script.Saw("close 9"); }));
    CHECK_EQ(here.End(State::Retrying), "This computer was asleep.");
    Pause(300);
    CHECK_EQ(script.Count("connected"), 1); // Not before it wakes.
    here.sender->Wake();
    CHECK(WaitFor([&] { return script.Count("connected") == 2 && here.Is(State::Connected); }));
}

TEST(switching_off_tells_the_other_side)
{
    Script script(kUse);
    Computer here(script.port);
    CHECK(script.WaitForMoreThan(5));
    here.sender = nullptr;
    CHECK(WaitFor([&] { return script.Saw("ended"); }));
    const auto events = script.Events();
    CHECK_EQ(events[events.size() - 2], "close 1"); // And nothing after it.
}

// The picture

TEST(frames_go_out_only_while_the_picture_is_in_use_and_in_its_size)
{
    Script script(Join({ kWelcome, CameraMessage(k720, false) }));
    Computer here(script.port);
    CHECK(WaitFor([&] { return here.Is(State::Connected); }));
    Pause(300);
    CHECK_EQ(script.Frames().size(), size_t(0));
    CHECK_EQ(here.asked.load(), 0); // Nothing is captured.
    CHECK(!here.sender->Status().wanted);
    CHECK_EQ(here.Line(), "Connected to other (direct), its camera is not in use");

    script.Send(CameraMessage(k720, true));
    CHECK(script.WaitForMoreThan(5));
    CHECK(script.Frames()[0].key && script.Frames()[0].size == k720);
    CHECK_EQ(here.Line(), "Sending to other (direct)");
    CHECK(here.sender->Status().wanted == k720);
    script.Send(CameraMessage(k1080, true));
    CHECK(WaitFor([&] { return script.Frames().back().size == k1080; }));
    CHECK(WaitFor([&] { return here.sender->Status().wanted == k1080; }));
    Pause(200);

    const int rests = here.rests;
    script.Send(CameraMessage(k1080, false));
    CHECK(WaitFor([&] { return here.rests > rests; }));
    const int asked = here.asked;
    CHECK(script.WaitUntilQuiet());
    const auto count = script.Frames().size();
    Pause(300);
    CHECK_EQ(script.Frames().size(), count);
    CHECK_EQ(here.asked.load(), asked);
    script.Send(CameraMessage(k1080, true));
    CHECK(script.WaitForMoreThan(count + 5));

    // The first of each size, and the first after the pause. The reader has checked every frame.
    const auto frames = script.Frames();
    for (size_t i = 0; i < frames.size(); ++i)
        CHECK_EQ(frames[i].key, i == 0 || !(frames[i].size == frames[i - 1].size) || i == count);
}

TEST(thirty_pictures_a_second)
{
    Script script(Join({ kWelcome, CameraMessage(k1080, true) }));
    Computer here(script.port);
    CHECK(script.WaitForMoreThan(15));
    CHECK(check::OneOfThree([&] {
        const auto from = script.Frames().size();
        const int64_t begin = Us();
        Pause(3000);
        const double each = double(script.Frames().size() - from) / (double(Us() - begin) / 1e6);
        std::printf("      %.1f pictures a second at 1920x1080\n", each);
        return each > 29 && each < 31;
    }));
}

TEST(a_key_frame_when_asked_and_none_otherwise)
{
    Script script(kUse);
    Computer here(script.port);
    CHECK(script.WaitForMoreThan(20));
    const auto keys = [&] {
        const auto all = script.Frames();
        return std::count_if(all.begin(), all.end(), [](const auto& f) { return f.key; });
    };
    CHECK_EQ(keys(), 1);
    script.Send(KeyMessage());
    CHECK(WaitFor([&] { return keys() == 2; }));
    Pause(300);
    CHECK_EQ(keys(), 2);
}

TEST(a_still_picture_is_not_sent_forever)
{
    Script script(kUse);
    std::atomic<bool> fresh = true;
    Computer here(script.port, [&](Size size, std::vector<uint8_t>& i420) {
        if (!fresh.exchange(false)) return false;
        i420 = Drawing(size, 0);
        return true;
    });
    CHECK(script.WaitForMoreThan(5));
    CHECK(script.WaitUntilQuiet());
    const auto count = script.Frames().size();
    CHECK(count >= 28 && count <= 34); // The pictures of a second, until it is sharp.
    Pause(300);
    CHECK_EQ(script.Frames().size(), count);
    script.Send(KeyMessage()); // Also of a still picture.
    CHECK(WaitFor([&] { return script.Frames().size() == count + 1 && script.Frames().back().key; }));
    fresh = true;
    CHECK(script.WaitForMoreThan(count + 5));
}

// On a link of 4 Mbit/s a frame may be 100 KB, and a page of small text at 1920x1080 needs many such frames until it
// is fine: more than fit in the first seconds. The sender goes on, also after the 3 seconds at which it used to stop,
// until the next step would be a frame larger than one may be, and only then stops.
TEST(on_a_slow_link_a_still_picture_is_sent_until_it_is_as_fine_as_the_link_allows_and_then_no_more)
{
    Script script(Join({ WelcomeMessage(), CameraMessage(k1080, true) }), 16 * 1024);
    script.bytesPerSecond = 4'000'000 / 8;
    script.keeps = true;
    const auto page = TextPages(k1080)[0];
    Computer here(script.port, [&, first = true](Size, std::vector<uint8_t>& i420) mutable {
        if (!std::exchange(first, false)) return false;
        i420 = page;
        return true;
    });
    CHECK(script.WaitForMoreThan(5));
    // It has stopped when a second and a half bring nothing more.
    std::vector<size_t> counts{ script.Frames().size() };
    const auto stopped = [&] { return counts.size() >= 4 && counts[counts.size() - 4] == counts.back(); };
    for (int i = 0; i < 60 && !stopped(); ++i) {
        script.Send(PingMessage()); // Or the sender takes the other side for gone after 6 seconds.
        Pause(500);
        counts.push_back(script.Frames().size());
    }
    CHECK(stopped());

    // How far the brightness is off, on average, in each picture.
    const auto frames = script.Frames();
    H264Decoder decoder(k1080);
    std::vector<uint8_t> i420;
    std::vector<double> off;
    size_t keys = 0, largest = 0;
    for (const auto& frame : frames) {
        keys += frame.key;
        largest = std::max(largest, frame.bytes);
        CHECK(decoder.Decode(frame.data, i420));
        const size_t pixels = size_t(k1080.width) * k1080.height;
        uint64_t sum = 0;
        for (size_t i = 0; i < pixels; ++i) sum += uint64_t(std::abs(page[i] - i420[i]));
        off.push_back(double(sum) / double(pixels));
    }
    CHECK(off.size() > 30);
    std::printf("      %zu frames in %.1f seconds, the largest %zu KB; off by %.2f at first, %.2f after a second, %.2f in the end\n", frames.size(),
                double(counts.size() - 4) / 2, largest / 1024, off.front(), off[30], off.back());
    CHECK_EQ(keys, size_t(1)); // It was not made coarse again, as a key frame.
    CHECK(largest <= 200'000);
    // The encoder alone, with frames of any size, gets this page to 0.55. Here it ends at 0.8 to 0.9, and after the 3
    // seconds of before it was at 1.2.
    CHECK(off.back() < 1.0);
}

TEST(what_cannot_be_encoded_ends_it)
{
    Script script(kUse);
    Computer here(script.port, [](Size, std::vector<uint8_t>& i420) { i420.assign(100, 0); return true; });
    CHECK_EQ(here.End(), "This computer could not encode the picture.");
    CHECK(WaitFor([&] { return script.Saw("close 8"); }));
}

// The network stands still for two seconds. Without skipping, all 60 pictures of that time would come late.
TEST(when_the_network_falls_behind_pictures_are_skipped_and_not_queued)
{
    Script script(kUse, 32 * 1024);
    const auto pages = TextPages(k720);
    Computer here(script.port, [&, n = size_t(0)](Size, std::vector<uint8_t>& i420) mutable { i420 = pages[n++ / 3 % pages.size()]; return true; });
    CHECK(script.WaitForMoreThan(30));
    script.reads = false;
    const int64_t stalled = Us();
    Pause(2000);
    const int64_t again = Us();
    script.reads = true;
    CHECK(WaitFor([&] { return script.Frames().back().time > again + 800'000; }));
    size_t queued = 0, bytes = 0;
    int64_t worst = 0;
    for (const auto& f : script.Frames()) {
        if (f.time > stalled + 50'000 && f.time < again - 50'000) ++queued, bytes += f.bytes;
        if (f.time > again + 500'000) worst = std::max(worst, f.arrived - f.time);
    }
    std::printf("      %zu pictures of the 2 seconds came late, %zu KB; afterwards at most %lld ms late\n", queued, bytes / 1024, static_cast<long long>(worst / 1000));
    CHECK(queued < 20);
    CHECK(worst < 200'000);
    CHECK_EQ(script.Count("ended"), 0); // Every frame that was encoded came, by the rules.
}

TEST(on_a_slow_network_the_picture_gets_coarser_and_not_older)
{
    Script script(kUse, 16 * 1024);
    script.bytesPerSecond = 2'500'000 / 8;
    const auto pages = TextPages(k720);
    // Another page every 60 pictures, and a bar that moves.
    std::atomic<int> page = 0;
    Computer here(script.port, [&, n = 0](Size size, std::vector<uint8_t>& i420) mutable {
        page = ++n / 60;
        i420 = pages[size_t(page) % pages.size()];
        for (uint32_t y = 300; y < 340; ++y) std::fill_n(i420.begin() + ptrdiff_t(y * size.width + uint32_t(n * 8 % 1200)), 60, uint8_t(16));
        return true;
    });
    CHECK(script.WaitForMoreThan(5));
    Pause(1000); // To find out.
    CHECK(check::OneOfThree([&] {
        // A new page takes a while to get through. The 4 seconds always begin with one, or it would be luck how many
        // they have.
        const int old = page;
        CHECK(WaitFor([&] { return page != old; }));
        const auto from = script.Frames().size();
        Pause(4000);
        std::vector<int64_t> late;
        const auto frames = script.Frames();
        for (size_t i = from; i < frames.size(); ++i) late.push_back(frames[i].arrived - frames[i].time);
        std::sort(late.begin(), late.end());
        if (late.empty()) return false;
        std::printf("      %zu pictures in 4 seconds, usually %lld ms old, at most %lld\n", late.size(),
                    static_cast<long long>(late[late.size() / 2] / 1000), static_cast<long long>(late.back() / 1000));
        return late.size() > 40 && late[late.size() / 2] < 200'000;
    }));
}

// Some rows are another text in every picture. At full quality that is twice what the network takes, so either the
// pictures get coarser, or half of them are missing.
TEST(on_a_slow_network_the_bit_rate_goes_down_and_every_picture_comes)
{
    Script script(kUse, 16 * 1024);
    script.bytesPerSecond = 2'500'000 / 8;
    const auto pages = TextPages(k720);
    Computer here(script.port, [&, n = size_t(0)](Size, std::vector<uint8_t>& i420) mutable {
        i420 = pages[0];
        const auto& other = pages[1 + n++ % 4];
        const auto from = ptrdiff_t(k720.width) * 270, to = from + ptrdiff_t(k720.width) * 36;
        std::copy(other.begin() + from, other.begin() + to, i420.begin() + from);
        return true;
    }, [](SenderOptions& o) { o.silence = 60'000; }); // The script does not ping.
    CHECK(script.WaitForMoreThan(5));
    Pause(3000); // To find out.
    CHECK(check::OneOfThree([&] {
        const auto from = script.Frames().size();
        Pause(3000);
        const auto frames = script.Frames();
        size_t bytes = 0;
        std::vector<int64_t> late;
        for (size_t i = from; i < frames.size(); ++i) bytes += frames[i].bytes, late.push_back(frames[i].arrived - frames[i].time);
        if (late.empty()) return false;
        std::sort(late.begin(), late.end());
        std::printf("      %zu pictures in 3 seconds, %.1f Mbit/s, usually %lld ms old, at most %lld\n", late.size(), double(bytes) * 8 / 3e6,
                    static_cast<long long>(late[late.size() / 2] / 1000), static_cast<long long>(late.back() / 1000));
        return late.size() >= 80 && late[late.size() / 2] < 200'000;
    }));
    CHECK_EQ(script.Count("ended"), 0);
}

// The app's own receiver

namespace {
// A receiver as the app has it, with a camera that a test switches on and off.
struct Other {
    explicit Other(bool approved)
    {
        Clear();
        if (approved) machines.Add({ "nHERE", "7", "here" });
        ReceiverOptions options;
        options.tailscale = [](const QStringList& arguments, const std::atomic<bool>&) -> std::optional<std::string> {
            if (arguments.first() == QStringLiteral("status"))
                return R"({"BackendState":"Running","Self":{"ID":"nOTHER","UserID":7,"TailscaleIPs":["100.64.0.2"]}})";
            return R"({"Node":{"StableID":"nHERE","User":7,"Addresses":["127.0.0.1/32"],"ComputedName":"here"},"UserProfile":{"ID":7}})";
        };
        options.loopback = true;
        options.port = port;
        receiver = std::make_unique<Receiver>(std::move(options), machines, [this](std::shared_ptr<const Finished> picture) {
            const std::lock_guard hold(lock);
            shown = std::move(picture);
        }, [] {});
        CHECK(WaitFor([&] { return receiver->Status().state == ReceiverStatus::State::Waiting; }));
    }
    ~Other()
    {
        receiver = nullptr;
        Clear();
    }
    void Clear() const
    {
        QSettings settings(QStringLiteral("DeskCam"), file);
        settings.clear();
        settings.sync();
        fs::remove(settings.fileName().toStdString());
    }
    // How many pixels of the picture are far from `drawn`; -1 when black is shown.
    int Off(Size size, const std::vector<uint8_t>& drawn)
    {
        const std::lock_guard hold(lock);
        return shown && shown->size == size ? FarOff(drawn, shown->i420) : -1;
    }

    const QString file = QStringLiteral("DeskCam-sender-tests-%1").arg(getpid());
    const uint16_t port = uint16_t(40000 + getpid() % 7000);
    Machines machines{ file };
    std::mutex lock;
    std::shared_ptr<const Finished> shown;
    std::unique_ptr<Receiver> receiver;
};
}

// Try it, step 1.
TEST(the_apps_receiver_shows_what_the_app_sends)
{
    Other other(false);
    other.receiver->SetCamera({ k720, true });
    std::atomic<uint64_t> frame = 0;
    Computer here(other.port, [&](Size size, std::vector<uint8_t>& i420) { i420 = Drawing(size, frame); return true; });

    CHECK(WaitFor([&] { return here.Is(State::Asking) && other.receiver->Status().question; }));
    CHECK_EQ(here.Line(), "Waiting until other allows this computer");
    CHECK_EQ(here.asked.load(), 0);
    other.receiver->Answer(other.receiver->Status().question, true);
    for (const Size size : { k720, k1080 }) {
        other.receiver->SetCamera({ size, true });
        for (const uint64_t n : { 5, 60, 100 }) {
            frame = n;
            const auto drawn = Drawing(size, n);
            CHECK(WaitFor([&] { const int off = other.Off(size, drawn); return off >= 0 && off < 200; }));
        }
    }
    CHECK(here.Is(State::Connected) && here.sender->Status().wanted);

    other.receiver->SetCamera({ k1080, false });
    CHECK(WaitFor([&] { return !here.sender->Status().wanted; }));
    other.receiver->SetCamera({ k720, true });
    CHECK(WaitFor([&] { return other.Off(k720, Drawing(k720, 100)) >= 0; }));

    here.sender = nullptr;
    CHECK(WaitFor([&] { return other.receiver->Status().reason == QStringLiteral("here stopped sending."); }));
    CHECK_EQ(other.Off(k720, Drawing(k720, 0)), -1);
}

TEST(the_apps_receiver_refuses_and_switches_off)
{
    Other other(false);
    {
        Computer here(other.port);
        CHECK(WaitFor([&] { return other.receiver->Status().question != 0; }));
        other.receiver->Answer(other.receiver->Status().question, false);
        CHECK_EQ(here.End(), "other does not allow this computer to send.");
    }
    other.machines.Add({ "nHERE", "7", "here" });
    other.receiver = nullptr;
    Computer nobody(other.port);
    CHECK_EQ(nobody.End(), "other refused, is off or does not have Receive on.");
}

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    return check::RunAll(argc > 1 ? argv[1] : "");
}
