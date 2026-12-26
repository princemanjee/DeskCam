// The app's sender against connections on 127.0.0.1, with a stand-in for Tailscale. Needs no setup and
// shows nothing on screen.
#include "sender.h"

#include "app/feed.h"
#include "app/feed_sender.h"
#include "app/h264_decoder.h"
#include "app/h264_encoder.h"
#include "app/receiver.h"
#include "check.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;
using namespace deskcam;
using namespace deskcam::testing;

namespace {
const fs::path kSamples = DESKCAM_SAMPLES;
constexpr Size k720{ 1280, 720 };
constexpr Size k1080{ 1920, 1080 };

bool WaitFor(const std::function<bool()>& ready, DWORD ms = 5000)
{
    for (const auto end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(5))
        if (ready()) return true;
    return ready();
}

// For pictures. How soon they come depends on what else the computer does, so this only ends a test that hangs.
// The tests that promise a speed measure it themselves.
constexpr DWORD kBusy = 30'000;

// Pages of small text, every one another: hard to encode, so the encoder uses all it may have.
std::vector<std::vector<uint8_t>> TextPages(Size size)
{
    std::vector<std::vector<uint8_t>> pages;
    for (unsigned page = 0; page < 5; ++page) {
        auto& picture = pages.emplace_back(BlackNv12(size));
        std::fill_n(picture.begin(), size_t(size.width) * size.height, uint8_t(235));
        std::srand(page);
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

double Ms()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
uint64_t Us()
{
    LARGE_INTEGER unit, t;
    QueryPerformanceFrequency(&unit);
    QueryPerformanceCounter(&t);
    return uint64_t(double(t.QuadPart) * 1e6 / double(unit.QuadPart));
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
public:
    // `answer` is written when HELLO came. A small receiveBuffer keeps the network from hiding what waits.
    explicit Script(Bytes answer, int receiveBuffer = 0) : answer_(std::move(answer))
    {
        WSADATA data;
        CHECK(!WSAStartup(MAKEWORD(2, 2), &data));
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (receiveBuffer) setsockopt(listener_, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&receiveBuffer), sizeof(receiveBuffer));
        sockaddr_in at{};
        at.sin_family = AF_INET;
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        CHECK(!bind(listener_, reinterpret_cast<const sockaddr*>(&at), sizeof(at)));
        int size = sizeof(at);
        CHECK(!getsockname(listener_, reinterpret_cast<sockaddr*>(&at), &size));
        port = ntohs(at.sin_port);
        CHECK(!listen(listener_, 4));
        thread_ = std::jthread([this](std::stop_token stop) { Run(stop); });
    }
    ~Script()
    {
        thread_.request_stop();
        thread_.join();
        closesocket(listener_);
    }

    struct Got {
        uint64_t time = 0, arrived = 0; // Microseconds, the same clock.
        Size size;
        bool key = false;
        size_t bytes = 0;
    };
    std::vector<Got> Frames() const { return With([&] { return frames_; }); }
    bool WaitForMoreThan(size_t frames) const { return WaitFor([&] { return Frames().size() > frames; }, kBusy); }
    // Until all that was sent has been read: no picture for 300 ms.
    bool WaitUntilQuiet() const
    {
        size_t count = Frames().size();
        uint64_t since = GetTickCount64();
        return WaitFor([&] {
            if (const size_t now = Frames().size(); now != count) {
                count = now;
                since = GetTickCount64();
            }
            return GetTickCount64() >= since + 300;
        }, kBusy);
    }
    // One word for each message or event, in order.
    std::vector<std::string> Events() const { return With([&] { return events_; }); }
    bool Saw(const std::string& event) const
    {
        const auto all = Events();
        return std::find(all.begin(), all.end(), event) != all.end();
    }
    int Count(const std::string& event) const
    {
        const auto all = Events();
        return int(std::count(all.begin(), all.end(), event));
    }
    void Send(const Bytes& bytes) { With([&] { toSend_.insert(toSend_.end(), bytes.begin(), bytes.end()); return 0; }); }
    void Drop() { drop_ = true; } // Without a word, as when a machine dies.

    std::atomic<bool> reads = true;
    // It writes PING every 2 seconds, as a receiver does. Without it the sender ends the connection after 6 seconds
    // of silence, by the rules: a test that takes longer needs it.
    std::atomic<bool> pings = false;
    std::atomic<int> bytesPerSecond = 0; // 0: as fast as it goes.
    std::atomic<int> mostAtOnce = 4096;  // Bytes that it reads in one go. A fast way needs more: what comes in 10 ms.
    uint16_t port = 0;

private:
    template <class F>
    auto With(F&& f) const
    {
        std::lock_guard hold(lock_);
        return f();
    }
    void Event(std::string what) { With([&] { events_.push_back(std::move(what)); return 0; }); }

    void Run(std::stop_token stop)
    {
        while (!stop.stop_requested()) {
            WSAPOLLFD poll{ listener_, POLLRDNORM, 0 };
            if (WSAPoll(&poll, 1, 10) <= 0) continue;
            const SOCKET s = accept(listener_, nullptr, nullptr);
            Event("connected");
            Serve(s, stop);
            closesocket(s);
            Event("ended");
        }
    }
    void Serve(SOCKET s, std::stop_token stop)
    {
        FeedReader reader(FeedReader::Side::Receiver);
        reader.AllowFrames();
        std::vector<uint8_t> buffer(16 * 1024);
        double allowance = 0, last = Ms(), pinged = Ms();
        for (drop_ = false; !stop.stop_requested() && !drop_;) {
            Bytes out;
            With([&] { out.swap(toSend_); return 0; });
            if (pings && Ms() > pinged + 2000) { // As a receiver does, so that the sender knows it is there.
                const Bytes ping = PingMessage();
                out.insert(out.end(), ping.begin(), ping.end());
                pinged = Ms();
            }
            if (!out.empty()) send(s, reinterpret_cast<const char*>(out.data()), int(out.size()), 0);
            if (!reads) {
                Sleep(2);
                continue;
            }
            int most = int(buffer.size());
            if (bytesPerSecond) {
                const double now = Ms();
                allowance = std::min(allowance + (now - last) * bytesPerSecond / 1000, double(mostAtOnce));
                last = now;
                most = std::min(most, int(allowance));
                if (most < 512) {
                    Sleep(1);
                    continue;
                }
            }
            WSAPOLLFD poll{ s, POLLRDNORM, 0 };
            if (WSAPoll(&poll, 1, 2) <= 0) continue;
            const int got = recv(s, reinterpret_cast<char*>(buffer.data()), most, 0);
            if (got <= 0) return;
            allowance -= got;
            try {
                reader.Append({ buffer.data(), size_t(got) });
                while (const auto m = reader.Next()) {
                    if (m->type == MessageType::Hello) {
                        Event("hello");
                        send(s, reinterpret_cast<const char*>(answer_.data()), int(answer_.size()), 0);
                    }
                    if (m->type == MessageType::Ping) Event("ping");
                    if (m->type == MessageType::Close) Event("close " + std::to_string(m->reason));
                    if (m->type == MessageType::Frame) With([&] { frames_.push_back({ m->time, Us(), m->size, m->flag, m->data.size() }); return 0; });
                }
            } catch (const ProtocolError& e) {
                Event(std::string("error ") + e.what());
                return;
            }
        }
    }

    const Bytes answer_;
    SOCKET listener_ = INVALID_SOCKET;
    std::atomic<bool> drop_ = false;
    mutable std::mutex lock_;
    std::vector<Got> frames_;
    std::vector<std::string> events_;
    Bytes toSend_;
    std::jthread thread_;
};

// What the tailscale command says. A test can change it while the sender runs.
struct Tailnet {
    std::string id = "nOTHER", user = "7", state = "Running", curAddr = "10.0.0.2:41641";
    std::mutex lock;

    std::optional<std::string> Answer(const std::wstring& arguments)
    {
        std::lock_guard hold(lock);
        if (arguments == L"status --json")
            return R"({"BackendState":")" + state + R"(","Self":{"ID":"nPC","UserID":7},"Peer":{"k":{"ID":"nOTHER","CurAddr":")" + curAddr
                + R"(","Relay":"fra"}}})";
        if (!arguments.starts_with(L"whois --json --proto tcp 127.0.0.1:")) return std::nullopt;
        return R"({"Node":{"StableID":")" + id + R"(","User":)" + user
            + R"(,"Addresses":["127.0.0.1/32"],"ComputedName":"other"},"UserProfile":{"ID":)" + user + "}}";
    }
};

using Draw = std::function<bool(Size, std::vector<uint8_t>&)>;

// A sender as the app has it, with a picture that a test draws.
struct Pc {
    explicit Pc(uint16_t port, Draw draw = {}, std::function<void(SenderOptions&)> change = {})
    {
        struct Drawn : Pictures {
            Pc& pc;
            Draw draw;
            Drawn(Pc& p, Draw d) : pc(p), draw(std::move(d)) {}
            bool Next(Size size, std::vector<uint8_t>& nv12) override
            {
                ++pc.asked;
                return draw(size, nv12);
            }
            void Rest() override { ++pc.rests; }
        };
        if (!draw) draw = [n = 0](Size size, std::vector<uint8_t>& nv12) mutable { nv12 = Drawing(size, uint64_t(n++)); return true; };
        SenderOptions options;
        options.tailscale = [this](const std::wstring& arguments, HANDLE) { return tailnet.Answer(arguments); };
        options.address = "127.0.0.1";
        options.port = port;
        options.retry = { 50 };
        options.encoder = H264Encoder::Kind::Software; // It is there at once.
        if (change) change(options);
        sender = std::make_unique<FeedSender>(std::move(options), Peer{ "nOTHER", "other", "100.64.0.2", true },
            std::make_unique<Drawn>(*this, std::move(draw)), [this] { ++changes; });
    }
    bool Is(SenderStatus::State s) const { return sender->Status().state == s; }
    std::string Reason() const { return winrt::to_string(sender->Status().reason); }
    std::string Line() const { return winrt::to_string(StatusLine(sender->Status())); }
    // Waits until it gave up, or tries again, and says why.
    std::string End(SenderStatus::State state = State::Off)
    {
        if (!WaitFor([&] { return Is(state); })) return "still: " + Line();
        return Reason();
    }

    using State = SenderStatus::State;
    Tailnet tailnet;
    std::atomic<int> asked = 0, rests = 0, changes = 0;
    std::unique_ptr<FeedSender> sender; // Last: it uses the rest.
};
using State = SenderStatus::State;
void OnGpu(SenderOptions& o) { o.encoder = H264Encoder::Kind::Any; } // As the app does it.

const Bytes kWelcome = WelcomeMessage();
const Bytes kUse = Join({ WelcomeMessage(), CameraMessage(k720, true) });
}

// Encoder

// Every 30 pictures all of the picture is another page of small text. By itself the encoder then makes a frame of
// 400 to 700 KB. Told how large a frame may be, it makes the picture coarser, as a key frame, and what it sends can
// still be decoded and gets fine again.
TEST(no_frame_is_larger_than_it_may_be_and_the_picture_gets_fine_again)
{
    constexpr size_t kMost = 150'000;
    const auto pages = TextPages(k1080);
    for (const auto kind : { H264Encoder::Kind::Any, H264Encoder::Kind::Software }) {
        H264Encoder encoder(k1080, 10'000'000, kind);
        CHECK(encoder.SaysHowCoarse());
        H264Decoder decoder(k1080);
        std::vector<uint8_t> nv12;
        size_t largest = 0, all = 0;
        int keys = 0;
        double off = 0;
        for (uint64_t frame = 0; frame < 120; ++frame) {
            const auto& drawn = pages[frame / 30];
            bool key = frame == 0;
            const Bytes data = encoder.Encode(drawn, 1'000'000'000'000 + frame * 33'333, key, kMost);
            largest = std::max(largest, data.size());
            all += data.size();
            keys += key;
            CHECK(decoder.Decode(data, frame * 33'333, nv12) || WaitFor([&] { return decoder.TakeLate(nv12); }));
            if (frame % 30 != 29) continue;
            // How far a pixel is from what was drawn, on average, after a second of the same page.
            double sum = 0;
            const size_t count = size_t(k1080.width) * k1080.height;
            for (size_t i = 0; i < count; i += 7) sum += std::abs(drawn[i] - nv12[i]);
            off = std::max(off, sum / double(count / 7));
        }
        std::printf("      %s: the largest frame %zu KB, %d key frames, %.1f Mbit/s, a pixel is off by %.1f after a second\n",
            winrt::to_string(encoder.Name()).c_str(), largest / 1024, keys, double(all) * 8 / 4e6, off);
        CHECK(largest <= kMost);
        CHECK(keys >= 2 && keys <= 6); // The first, and one for a new page, unless it fits as it is.
        CHECK(off < 12);
    }
}

// A page of small text comes and then stands still, on a fast link: a frame may have 100 KB, as the sender says
// then. The new page is coarse at first. The sender goes on with a picture that stands still until it is as fine as
// it gets, so that is how long this goes on here too. Within 3 seconds a pixel is less than half a step of 255 from
// what was drawn.
TEST(a_page_that_stands_still_is_fine_within_three_seconds)
{
    constexpr size_t kMost = 100'000;
    const auto pages = TextPages(k1080);
    const size_t count = size_t(k1080.width) * k1080.height;
    double slowest = 0;
    int unfinished = 0;
    size_t tooLarge = 0;
    for (const auto kind : { H264Encoder::Kind::Any, H264Encoder::Kind::Software }) {
        H264Encoder encoder(k1080, 10'000'000, kind);
        H264Decoder decoder(k1080);
        std::vector<uint8_t> nv12;
        double fineAt = -1, doneAt = -1, after = 0, last = 0;
        size_t all = 0, largest = 0;
        for (uint64_t frame = 0; frame < 30 + 300 && doneAt < 0; ++frame) {
            const auto& drawn = pages[frame < 30 ? 0 : 1];
            bool key = frame == 0;
            const Bytes data = encoder.Encode(drawn, 1'000'000'000'000 + frame * 33'333, key, kMost, false, frame > 30);
            CHECK(decoder.Decode(data, frame * 33'333, nv12) || WaitFor([&] { return decoder.TakeLate(nv12); }));
            if (frame < 30) continue;
            all += data.size();
            largest = std::max(largest, data.size());
            double sum = 0;
            for (size_t i = 0; i < count; i += 7) sum += std::abs(drawn[i] - nv12[i]);
            last = sum / double(count / 7);
            const double seconds = double(frame - 29) / 30;
            if (fineAt < 0 && last < 0.5) fineAt = seconds;
            if (frame == 59) after = last;
            if (frame > 60 && encoder.IsAsFineAsItGets()) doneAt = seconds;
        }
        std::printf("      %s: a pixel is off by %.1f after 1 second, and by less than 0.5 after %.1f s; as fine as it gets after %.1f s, "
                    "off by %.2f, %zu KB in all, the largest frame %zu KB\n",
            winrt::to_string(encoder.Name()).c_str(), after, fineAt, doneAt, last, all / 1024, largest / 1024);
        slowest = std::max(slowest, fineAt < 0 ? 99 : fineAt);
        unfinished += doneAt < 0;
        tooLarge = std::max(tooLarge, largest);
    }
    CHECK(slowest <= 3);
    CHECK_EQ(unfinished, 0);
    CHECK(tooLarge <= kMost * 3 / 2 + 1000);
}

// Small text that scrolls up 6 lines of pixels with every picture. The encoder of Windows looks for what moved only
// close by: after 5 pictures that were skipped its frame costs what a whole new picture does. The sender counts on
// that, and does not skip with it: a picture that is as coarse as it gets is a small frame instead. What the encoder
// of the GPU does is only printed: they differ.
TEST(the_encoder_of_windows_does_not_find_again_what_moved_while_pictures_were_skipped)
{
    const auto pages = TextPages(k1080);
    for (const auto kind : { H264Encoder::Kind::Any, H264Encoder::Kind::Software }) {
        H264Encoder encoder(k1080, 2'400'000, kind);
        uint64_t n = 0;
        const auto frame = [&](int skipped, bool coarsest) {
            n += uint64_t(skipped) + 1;
            const auto& page = pages[0];
            auto nv12 = page;
            const size_t width = k1080.width, rows = k1080.height, up = size_t(n * 6 % rows);
            for (size_t y = 0; y < rows; ++y) std::copy_n(page.begin() + ptrdiff_t((y + up) % rows * width), width, nv12.begin() + ptrdiff_t(y * width));
            bool key = n == 1;
            return encoder.Encode(nv12, 1'000'000 + n * 33'333, key, 100'000, coarsest).size();
        };
        const size_t whole = frame(0, false);
        for (int i = 0; i < 20; ++i) frame(0, false);
        const size_t coarsest = frame(0, true), afterSkipped = std::max(frame(5, false), frame(5, false));
        std::printf("      %s: a whole picture %zu KB, one that is as coarse as it gets %zu KB, one after 5 that were skipped %zu KB\n",
            winrt::to_string(encoder.Name()).c_str(), whole / 1024, coarsest / 1024, afterSkipped / 1024);
        if (encoder.OnGpu()) continue;
        CHECK(afterSkipped > whole / 2);
        CHECK(coarsest < whole / 5);
        CHECK(encoder.SkippingGainsNothing());
    }
}

// The encoder of Windows as all of them were before: it keeps to the bit rate by itself, and a frame is as large as
// it likes.
TEST(the_encoder_of_before_is_still_there)
{
    const auto pages = TextPages(k1080);
    H264Encoder encoder(k1080, 10'000'000, H264Encoder::Kind::SoftwareAsBefore);
    CHECK(!encoder.SaysHowCoarse());
    CHECK(encoder.IsAsFineAsItGets());
    size_t largest = 0;
    for (uint64_t frame = 0; frame < 60; ++frame) {
        bool key = frame == 0;
        largest = std::max(largest, encoder.Encode(pages[frame / 30], 1'000'000 + frame * 33'333, key, 100'000).size());
    }
    std::printf("      the largest frame %zu KB\n", largest / 1024);
    CHECK(largest > 200'000);
}

TEST(the_encoder_gives_every_picture_at_once_and_as_it_was_drawn)
{
    for (const auto kind : { H264Encoder::Kind::Any, H264Encoder::Kind::Software })
        for (const Size size : { k720, k1080 }) {
            const double begin = Ms();
            H264Encoder encoder(size, size == k720 ? 6'000'000 : 10'000'000, kind);
            const double ready = Ms();
            H264Decoder decoder(size);
            std::vector<uint8_t> nv12;
            double worst = 0, all = 0;
            for (uint64_t frame = 0; frame < 40; ++frame) {
                const auto drawn = Drawing(size, frame);
                bool key = frame == 0 || frame == 20;
                const bool wanted = key;
                const double before = Ms();
                const Bytes data = encoder.Encode(drawn, 1'000'000'000'000 + frame * 33'333, key);
                all += Ms() - before;
                worst = std::max(worst, Ms() - before);
                CHECK_EQ(key, wanted); // None that was not asked for.
                CHECK(decoder.Decode(data, frame * 33'333, nv12) || WaitFor([&] { return decoder.TakeLate(nv12); }));
                int far_off = 0;
                for (size_t i = 0; i < drawn.size(); i += 7) far_off += std::abs(drawn[i] - nv12[i]) > 60;
                if (far_off > 200) check::Fail(__FILE__, __LINE__, "frame " + std::to_string(frame) + ": " + std::to_string(far_off) + " pixels are far off");
            }
            std::printf("      %ux%u, %s: ready in %.0f ms, %.1f ms a picture, worst %.1f\n", size.width, size.height,
                winrt::to_string(encoder.Name()).c_str(), ready - begin, all / 40, worst);
        }
}

TEST(the_encoder_keeps_to_its_bit_rate_and_follows_a_new_one)
{
    const auto pages = TextPages(k720);
    for (const auto kind : { H264Encoder::Kind::Any, H264Encoder::Kind::Software }) {
        H264Encoder encoder(k720, 6'000'000, kind);
        uint64_t frame = 0;
        // most: bytes that a frame may have, as the sender says it: what the link carries in a fifth of a second. All
        // of the picture is another twice a second, and such a picture is then a key frame that nobody asked for.
        const auto bits = [&](int seconds, size_t most) {
            size_t bytes = 0;
            for (int i = 0; i < seconds * 30; ++i, ++frame) {
                bool key = frame == 0;
                bytes += encoder.Encode(pages[frame / 15 % pages.size()], frame * 33'333, key, most).size();
                CHECK(key || frame);
            }
            return double(bytes) * 8 / seconds;
        };
        bits(1, 100'000);
        const double fast = bits(2, 100'000);
        encoder.SetBitRate(1'500'000);
        bits(1, 62'500);
        const double slow = bits(2, 62'500);
        std::printf("      %s: %.1f Mbit/s of 6, then %.1f of 1.5\n", winrt::to_string(encoder.Name()).c_str(), fast / 1e6, slow / 1e6);
        CHECK(fast < 9'000'000);
        CHECK(slow < 3'500'000 && slow < fast);
    }
}

// Consent and identity

TEST(a_stranger_gets_not_one_byte)
{
    struct Case { const char* id; const char* user; const char* state; const char* why; };
    for (const Case& c : { Case{ "nOTHER", "8", "Running", "other is not one of your own machines." },
             Case{ "nSOMEBODY", "7", "Running", "Tailscale does not know who answered as other." },
             Case{ "nPC", "7", "Running", "That is this PC itself." }, Case{ "nOTHER", "7", "Stopped", "Tailscale is not running." } }) {
        Script script(kUse);
        Pc pc(script.port, {}, [&](SenderOptions& o) {
            o.tailscale = [c](const std::wstring& arguments, HANDLE) {
                Tailnet t;
                t.id = c.id;
                t.user = c.user;
                t.state = c.state;
                return t.Answer(arguments);
            };
        });
        CHECK_EQ(pc.End(), c.why);
        CHECK(WaitFor([&] { return script.Saw("ended"); }));
        CHECK_EQ(script.Events().size(), size_t(2)); // Connected, ended.
    }
}

TEST(a_machine_that_is_no_longer_mine_is_left)
{
    Script script(kUse);
    Pc pc(script.port, {}, [](SenderOptions& o) { o.firstRecheck = o.recheck = 100; });
    CHECK(script.WaitForMoreThan(10));
    CHECK(pc.Is(State::Connected)); // It was checked again and is still mine.
    {
        std::lock_guard hold(pc.tailnet.lock);
        pc.tailnet.user = "8";
    }
    CHECK_EQ(pc.End(), "other is not one of your own machines.");
    CHECK(WaitFor([&] { return script.Saw("ended"); }));
    Sleep(200);
    CHECK_EQ(script.Count("connected"), 1);
}

TEST(nobody_there_the_first_time_is_final)
{
    uint16_t port = 0;
    { port = Script(kUse).port; }
    Pc pc(port);
    CHECK_EQ(pc.End(), "other refused, is off or does not have Receive on.");
    CHECK_EQ(pc.Line(), "Not sending: other refused, is off or does not have Receive on.");
}

TEST(no_answer_to_hello_ends_it)
{
    Script script({});
    Pc pc(script.port, {}, [](SenderOptions& o) { o.answer = 400; });
    CHECK_EQ(pc.End(), "other refused, is off or does not have Receive on.");
    CHECK(WaitFor([&] { return script.Saw("close 7"); }));
}

// What the other side says

TEST(every_reason_has_its_words_and_only_some_are_tried_again)
{
    struct Case { int reason; const char* why; bool again; };
    for (const Case& c : { Case{ 1, "other switched Receive off.", false }, Case{ 2, "other has another version of DeskCam.", false },
             Case{ 3, "other does not allow this PC to send.", false }, Case{ 4, "Nobody answered the question on other.", false },
             Case{ 5, "other already gets a picture from another machine.", false }, Case{ 6, "other did not understand this PC.", false },
             Case{ 7, "The connection to other was lost.", true }, Case{ 8, "other could not show the picture.", false },
             Case{ 9, "other went to sleep.", true }, Case{ 77, "other closed the connection (reason 77).", false } }) {
        Script script(Join({ kWelcome, CloseMessage(CloseReason(c.reason)) }));
        Pc pc(script.port, {}, [](SenderOptions& o) { o.retry = { 400 }; });
        CHECK_EQ(pc.End(c.again ? State::Retrying : State::Off), c.why);
        Sleep(50);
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
            Pc pc(script.port, {}, [](SenderOptions& o) { o.retry = { 5000 }; });
            if (last.starts_with("error cut-short") || last == "end\n") {
                // Whole or not, the connection ends there.
                if (!WaitFor([&] { return script.Saw("hello"); })) fail("no HELLO");
                Sleep(150);
                script.Drop();
                const bool welcome = text.find("welcome") != text.npos;
                const std::string why = pc.End(welcome ? State::Retrying : State::Off);
                if (why != (welcome ? "The connection to other was lost." : "other refused, is off or does not have Receive on.")) fail(why);
            } else if (last.starts_with("error")) {
                const bool version = last == "error version\n";
                const std::string why = pc.End();
                if (why.find(version ? "another version" : last.substr(6, last.size() - 7)) == why.npos) fail(why);
                if (!WaitFor([&] { return script.Saw(version ? "close 2" : "close 6"); })) fail("not closed with the reason");
            } else {
                if (!last.starts_with("close reason=")) fail(last);
                if (!WaitFor([&] { return pc.Is(State::Off) || pc.Is(State::Retrying); })) fail(pc.Line());
                Sleep(20);
                for (const auto& e : script.Events())
                    if (e.starts_with("close")) fail("a CLOSE was answered");
            }
            ++count;
        }
    CHECK(count >= 20);
}

// The connection

TEST(a_lost_connection_comes_back_by_itself)
{
    Script script(kUse);
    Pc pc(script.port, {}, [](SenderOptions& o) { o.retry = { 200 }; });
    CHECK(script.WaitForMoreThan(5));
    CHECK_EQ(pc.Line(), "Sending to other (direct)");
    script.Drop();
    CHECK_EQ(pc.End(State::Retrying), "The connection to other was lost.");
    CHECK_EQ(pc.Line(), "Sending to other: The connection to other was lost. Trying again...");
    const auto before = script.Frames().size();
    CHECK(script.WaitForMoreThan(before + 5));
    CHECK(script.Frames()[before].key);
    CHECK(pc.Is(State::Connected));
}

TEST(silence_ends_it_and_it_tries_again)
{
    Script script(Join({ kWelcome, CameraMessage(k720, false) }));
    Pc pc(script.port, {}, [](SenderOptions& o) { o.silence = 700; o.ping = 100; });
    CHECK(WaitFor([&] { return script.Saw("close 7"); }));
    CHECK(script.Count("ping") >= 3); // It said that it was here.
    CHECK(WaitFor([&] { return script.Count("connected") > 1; }));
}

TEST(sleep_closes_and_waking_connects_again)
{
    Script script(kUse);
    Pc pc(script.port);
    CHECK(script.WaitForMoreThan(5));
    pc.sender->Sleep();
    CHECK(WaitFor([&] { return script.Saw("close 9"); }));
    CHECK_EQ(pc.End(State::Retrying), "This PC was asleep.");
    Sleep(300);
    CHECK_EQ(script.Count("connected"), 1); // Not before it wakes.
    pc.sender->Wake();
    CHECK(WaitFor([&] { return script.Count("connected") == 2 && pc.Is(State::Connected); }));
}

TEST(switching_off_tells_the_other_side)
{
    Script script(kUse);
    Pc pc(script.port);
    CHECK(script.WaitForMoreThan(5));
    pc.sender = nullptr;
    CHECK(WaitFor([&] { return script.Saw("ended"); }));
    const auto events = script.Events();
    CHECK_EQ(events[events.size() - 2], "close 1"); // And nothing after it.
}

// The picture

TEST(frames_go_out_only_while_the_picture_is_in_use_and_in_its_size)
{
    Script script(Join({ kWelcome, CameraMessage(k720, false) }));
    Pc pc(script.port);
    CHECK(WaitFor([&] { return pc.Is(State::Connected); }));
    Sleep(300);
    CHECK_EQ(script.Frames().size(), size_t(0));
    CHECK_EQ(pc.asked.load(), 0); // Nothing is captured.
    CHECK_EQ(pc.Line(), "Connected to other (direct), its camera is not in use");

    script.Send(CameraMessage(k720, true));
    CHECK(script.WaitForMoreThan(5));
    CHECK(script.Frames()[0].key && script.Frames()[0].size == k720);
    CHECK_EQ(pc.Line(), "Sending to other (direct)");
    script.Send(CameraMessage(k1080, true));
    CHECK(WaitFor([&] { return script.Frames().back().size == k1080; }, kBusy));
    Sleep(200);

    const int rests = pc.rests;
    script.Send(CameraMessage(k1080, false));
    CHECK(WaitFor([&] { return pc.rests > rests; }));
    const int asked = pc.asked;
    CHECK(script.WaitUntilQuiet());
    const auto count = script.Frames().size();
    Sleep(300);
    CHECK_EQ(script.Frames().size(), count);
    CHECK_EQ(pc.asked.load(), asked);
    script.Send(CameraMessage(k1080, true));
    CHECK(script.WaitForMoreThan(count + 5));

    // The first of each size, and the first after the pause. The reader has checked every frame.
    const auto frames = script.Frames();
    for (size_t i = 0; i < frames.size(); ++i)
        CHECK_EQ(frames[i].key, i == 0 || frames[i].size != frames[i - 1].size || i == count);
}

namespace {
// What this PC can do at this moment: the least that a sender has to do for a picture, 30 times a second, with the
// sender's rule for one that is late. It draws the same picture and encodes it with the same encoder, and sends
// nothing. On a PC whose processor and graphics card are busy with other programs it makes fewer than 30, and so
// does any sender.
struct Beside {
    Beside()
    {
        thread = std::jthread([this](std::stop_token stop) {
            winrt::init_apartment();
            const winrt::handle timer(winrt::check_pointer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)));
            constexpr uint64_t kEach = 1'000'000 / 30;
            uint64_t due = Us(), n = 0;
            // An encoder that fails is opened again, and again that of the GPU if it can be. The sender goes on with
            // the encoder of Windows after such a failure, which may be faster on a PC whose graphics card is busy:
            // this loop must not be faster than the sender for a reason that the sender does not have.
            while (!stop.stop_requested()) {
                try {
                    H264Encoder encoder(k1080, 10'000'000, H264Encoder::Kind::Any);
                    onGpu = encoder.OnGpu();
                    for (; !stop.stop_requested(); ++n) {
                        if (const uint64_t now = Us(); now < due) {
                            LARGE_INTEGER wait;
                            wait.QuadPart = -int64_t((due - now) * 10);
                            SetWaitableTimer(timer.get(), &wait, 0, nullptr, nullptr, FALSE);
                            WaitForSingleObject(timer.get(), 100);
                        }
                        const uint64_t now = Us();
                        due = std::max(due + kEach, now - kEach); // Late ones are not made up for, as in the sender.
                        bool key = false;
                        encoder.Encode(Drawing(k1080, n), now, key);
                        ++made;
                    }
                } catch (const winrt::hresult_error& e) {
                    lastError = uint32_t(e.code());
                    ++errors;
                }
            }
            winrt::uninit_apartment();
        });
    }
    std::atomic<int> made = 0, errors = 0;
    std::atomic<uint32_t> lastError = 0;
    std::atomic<bool> onGpu = false;
    std::jthread thread; // Last: it uses the rest.
};
}

// A sender on a PC that has the time makes 30 pictures a second, and 28 at least. On a PC that is busy with other
// programs no sender can, and the limit of 28 said nothing about the sender: with the processor near 100 percent and
// the graphics card in use, the sender of before this test made 4.7 to 30 in such a stretch. So the sender is held
// against what the PC does in the same 3 seconds, beside it: 28 for every 30 of that. On a PC that has the time that
// is the 28 of before. A sender that is slow by itself still fails.
TEST(thirty_pictures_a_second)
{
    Script script(Join({ kWelcome, CameraMessage(k1080, true) }));
    Pc pc(script.port, {}, OnGpu);
    Beside beside;
    CHECK(script.WaitForMoreThan(15));
    CHECK(WaitFor([&] { return beside.made > 15; }, kBusy));
    CHECK(check::OneOfThree([&] {
        const auto from = script.Frames().size();
        const int madeBefore = beside.made;
        const uint64_t begin = Us();
        Sleep(3000);
        const double seconds = double(Us() - begin) / 1e6;
        const double each = double(script.Frames().size() - from) / seconds;
        const double can = std::min(30.0, double(beside.made - madeBefore) / seconds);
        std::printf("      %.1f pictures a second at 1920x1080, where this PC can %.1f now\n", each, can);
        if (beside.errors) std::printf("      the encoder beside it failed %d times, last with 0x%08X; on the GPU: %d\n", beside.errors.load(), beside.lastError.load(), int(beside.onGpu.load()));
        return each > can * 28 / 30 && each < 31;
    }));
}

TEST(a_key_frame_when_asked_and_none_otherwise)
{
    Script script(kUse);
    Pc pc(script.port);
    CHECK(script.WaitForMoreThan(20));
    const auto keys = [&] {
        const auto all = script.Frames();
        return std::count_if(all.begin(), all.end(), [](const auto& f) { return f.key; });
    };
    CHECK_EQ(keys(), 1);
    script.Send(KeyMessage());
    CHECK(WaitFor([&] { return keys() == 2; }));
    Sleep(300);
    CHECK_EQ(keys(), 2);
}

TEST(a_still_picture_is_not_sent_forever)
{
    Script script(kUse);
    std::atomic<bool> fresh = true;
    Pc pc(script.port, [&](Size size, std::vector<uint8_t>& nv12) {
        if (!fresh.exchange(false)) return false;
        nv12 = Drawing(size, 0);
        return true;
    }, OnGpu);
    CHECK(script.WaitForMoreThan(5));
    CHECK(script.WaitUntilQuiet());
    const auto count = script.Frames().size();
    CHECK(count >= 28 && count <= 34); // The pictures of a second, until it is sharp.
    Sleep(300);
    CHECK_EQ(script.Frames().size(), count);
    script.Send(KeyMessage()); // Also of a still picture.
    CHECK(WaitFor([&] { return script.Frames().size() == count + 1 && script.Frames().back().key; }, kBusy));
    fresh = true;
    CHECK(script.WaitForMoreThan(count + 5));
}

TEST(what_cannot_be_encoded_ends_it)
{
    Script script(kUse);
    Pc pc(script.port, [](Size, std::vector<uint8_t>& nv12) { nv12.assign(100, 0); return true; });
    CHECK_EQ(pc.End(), "This PC could not encode the picture.");
    CHECK(WaitFor([&] { return script.Saw("close 8"); }));
}

// The network stands still for two seconds. Without skipping, all 60 pictures of that time would come late.
TEST(when_the_network_falls_behind_pictures_are_skipped_and_not_queued)
{
    Script script(kUse, 32 * 1024);
    const auto pages = TextPages(k720);
    Pc pc(script.port, [&, n = size_t(0)](Size, std::vector<uint8_t>& nv12) mutable { nv12 = pages[n++ / 3 % pages.size()]; return true; });
    CHECK(script.WaitForMoreThan(30));
    script.reads = false;
    const uint64_t stalled = Us();
    Sleep(2000);
    const uint64_t again = Us();
    script.reads = true;
    CHECK(WaitFor([&] { return script.Frames().back().time > again + 800'000; }, kBusy));
    size_t queued = 0, bytes = 0, worst = 0;
    for (const auto& f : script.Frames()) {
        if (f.time > stalled + 50'000 && f.time < again - 50'000) {
            ++queued;
            bytes += f.bytes;
        }
        if (f.time > again + 500'000) worst = std::max<size_t>(worst, f.arrived - f.time);
    }
    std::printf("      %zu pictures of the 2 seconds came late, %zu KB; afterwards at most %zu ms late\n", queued, bytes / 1024, worst / 1000);
    CHECK(queued < 20);
    CHECK(worst < 200'000);
    CHECK_EQ(script.Count("ended"), 0); // Every frame that was encoded came, by the rules.
}

TEST(on_a_slow_network_the_picture_gets_coarser_and_not_older)
{
    Script script(kUse, 16 * 1024);
    script.pings = true; // It takes longer than the 6 seconds of silence after which the sender ends the connection.
    script.bytesPerSecond = 2'500'000 / 8;
    const auto pages = TextPages(k720);
    // Another page every 60 pictures, and a bar that moves.
    std::atomic<int> page = 0;
    Pc pc(script.port, [&, n = 0](Size size, std::vector<uint8_t>& nv12) mutable {
        page = ++n / 60;
        nv12 = pages[size_t(page) % pages.size()];
        for (uint32_t y = 300; y < 340; ++y) std::fill_n(nv12.begin() + ptrdiff_t(y * size.width + n * 8 % 1200), 60, uint8_t(16));
        return true;
    });
    CHECK(script.WaitForMoreThan(5));
    Sleep(1000); // To find out.
    CHECK(check::OneOfThree([&] {
        // A new page takes a second to get through. The 4 seconds always begin with one, or it would be luck how
        // many they have.
        const int old = page;
        CHECK(WaitFor([&] { return page != old; }, kBusy));
        const auto from = script.Frames().size();
        Sleep(4000);
        std::vector<uint64_t> late;
        const auto frames = script.Frames();
        for (size_t i = from; i < frames.size(); ++i) late.push_back(frames[i].arrived - frames[i].time);
        std::sort(late.begin(), late.end());
        if (late.empty()) return false;
        std::printf("      %zu pictures in 4 seconds, usually %llu ms old, at most %llu\n", late.size(), late[late.size() / 2] / 1000, late.back() / 1000);
        return late.size() > 40 && late[late.size() / 2] < 200'000;
    }));
}

// If the encoder of Windows cannot be told how coarse a picture is, the sender is as it was before: the encoder keeps
// to the bit rate by itself, and the bit rate has the rules of before. No PC is known where that is so; a test can ask
// for it.
TEST(with_an_encoder_that_keeps_to_the_bit_rate_by_itself_the_sender_is_as_before)
{
    Script script(kUse, 16 * 1024);
    script.pings = true;
    script.bytesPerSecond = 2'500'000 / 8;
    const auto pages = TextPages(k720);
    Pc pc(script.port, [&, n = 0](Size, std::vector<uint8_t>& nv12) mutable { nv12 = pages[size_t(++n / 60) % pages.size()]; return true; },
        [](SenderOptions& o) { o.encoder = H264Encoder::Kind::SoftwareAsBefore; });
    CHECK(script.WaitForMoreThan(5));
    const auto from = script.Frames().size();
    Sleep(3000);
    const auto frames = script.Frames();
    size_t largest = 0;
    uint64_t late = 0;
    for (size_t i = from; i < frames.size(); ++i) largest = std::max(largest, frames[i].bytes), late = std::max<uint64_t>(late, frames[i].arrived - frames[i].time);
    std::printf("      %zu pictures in 3 seconds, the largest frame %zu KB, at most %llu ms old\n", frames.size() - from, largest / 1024, late / 1000);
    CHECK(frames.size() - from > 30);
    CHECK_EQ(script.Count("ended"), 0);
}

// The same way as in linux/tests/slow_way_tests.cpp and in SlowWayTests.swift on the Mac: 16 Mbit/s, then 4 for 10
// seconds, then 16 again, at 1920x1080, with all of the picture another every 5 seconds. Here the way is slow where
// it is read, nothing on it takes 32 ms, and the frames are not decoded: a frame is late from when it was made to
// when it was read, and for how sharp the picture is there are only its bits a second.
TEST(on_a_way_that_gets_slow_the_picture_is_never_half_a_second_old_and_soon_has_its_bits_again)
{
    constexpr int kFast = 16'000'000 / 8, kSlow = 4'000'000 / 8; // Bytes a second.
    constexpr size_t kEach = 10; // Seconds before, in and after the slow time.
    // It measures time, so it never runs beside other tests: `bun run check` runs it alone after them, and `bun run
    // slow` only it. Run with the others it says so and passes.
    if (!GetEnvironmentVariableW(L"DESKCAM_SLOW_WAY", nullptr, 0)) {
        std::printf("      NOT RUN: only alone, at the end of bun run check and with bun run slow\n");
        return;
    }
    const auto pages = TextPages(k1080);
    int failed = 0;
    for (const auto kind : { H264Encoder::Kind::Any, H264Encoder::Kind::Software }) {
        Script script(Join({ WelcomeMessage(), CameraMessage(k1080, true) }), 16 * 1024);
        script.pings = true; // Or the sender ends the connection every 6 seconds, as it did in this test at first.
        script.mostAtOnce = kFast / 100;
        script.bytesPerSecond = kFast;
        const uint64_t begin = Us();
        // The text moves up 6 lines of pixels with every picture, and it is another page every 5 seconds: the first
        // time after 2.5, so twice before the slow time, twice in it and twice after it.
        Pc pc(script.port, [&](Size size, std::vector<uint8_t>& nv12) {
            const uint64_t n = (Us() - begin) / 33'333;
            const auto& page = pages[size_t((n + 75) / 150 % pages.size())];
            const size_t width = size.width, rows = size.height, up = size_t(n * 6 % rows);
            nv12 = page; // Its colour is the same everywhere.
            for (size_t y = 0; y < rows; ++y)
                std::copy_n(page.begin() + ptrdiff_t((y + up) % rows * width), width, nv12.begin() + ptrdiff_t(y * width));
            return true;
        }, [&](SenderOptions& o) { o.encoder = kind; });
        CHECK(script.WaitForMoreThan(5));
        const uint64_t start = Us();
        Sleep(DWORD(kEach * 1000));
        script.bytesPerSecond = kSlow;
        Sleep(DWORD(kEach * 1000));
        script.mostAtOnce = kFast / 100;
        script.bytesPerSecond = kFast;
        Sleep(DWORD(kEach * 1000));
        const auto frames = script.Frames();
        const bool lost = script.Count("ended") != 0;
        std::string events;
        for (const auto& e : script.Events())
            if (e != "ping") events += " " + e;

        struct Second {
            int pictures = 0;
            size_t bytes = 0, largest = 0;
            uint64_t late = 0, old = 0;
        };
        std::vector<Second> seconds(3 * kEach + 1);
        uint64_t late = 0, old = 0;
        for (size_t i = 0; i < frames.size(); ++i) {
            const auto& f = frames[i];
            if (f.arrived < start) continue;
            auto& s = seconds[std::min(size_t((f.arrived - start) / 1'000'000), 3 * kEach)];
            ++s.pictures, s.bytes += f.bytes, s.largest = std::max(s.largest, f.bytes);
            s.late = std::max(s.late, f.arrived - f.time);
            // Until this one came, the one before was there.
            if (i) s.old = std::max(s.old, f.arrived - frames[i - 1].time);
            late = std::max(late, s.late), old = std::max(old, s.old);
        }
        std::printf("      %s\n", kind == H264Encoder::Kind::Any ? "the encoder of the GPU, if there is one" : "the encoder of Windows");
        std::printf("      second  pictures  Mbit/s  largest, KB  latest, ms  oldest shown, ms\n");
        for (size_t i = 0; i < 3 * kEach; ++i) {
            const auto& s = seconds[i];
            std::printf("      %4d %s %7d  %6.1f  %11d  %10d  %16d\n", int(i), i >= kEach && i < 2 * kEach ? "slow" : "    ", s.pictures, double(s.bytes) * 8 / 1e6,
                int(s.largest / 1024), int(s.late / 1000), int(s.old / 1000));
        }
        // Its bits again: within 5 seconds after the slow time there is a second with as many as a second usually
        // had before, or nearly.
        std::vector<size_t> before;
        for (size_t i = 0; i < kEach; ++i) before.push_back(seconds[i].bytes);
        std::sort(before.begin(), before.end());
        const size_t usual = before[kEach / 2];
        size_t again = 0;
        for (size_t i = 2 * kEach; i < 2 * kEach + 5; ++i) again = std::max(again, seconds[i].bytes);
        std::printf("      %d pictures; never more than %d ms late; the picture shown never older than %d ms\n", int(frames.size()), int(late / 1000), int(old / 1000));
        std::printf("      usually %.1f Mbit/s in a second before the slow time, and %.1f within 5 seconds after it\n", double(usual) * 8 / 1e6, double(again) * 8 / 1e6);
        std::printf("      the connection, without its pings:%s\n", events.c_str());
        // Both encoders are measured before the test fails for one of them.
        const bool good = !lost && frames.size() > 30 && late < 500'000 && old < 500'000 && again * 3 >= usual * 2;
        std::printf("      %s\n", good ? "as promised" : "NOT as promised");
        failed += !good;
    }
    CHECK_EQ(failed, 0);
}

// The app's own receiver

namespace {
// A receiver as the app has it, with a camera that a test switches on and off.
struct Other {
    explicit Other(bool approved)
    {
        RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
        if (approved) machines.Add({ "nPC", "7", "pc" });
        ReceiverOptions options;
        options.tailscale = [](const std::wstring& arguments, HANDLE) -> std::optional<std::string> {
            if (arguments == L"status --json") return R"({"BackendState":"Running","Self":{"ID":"nOTHER","UserID":7,"TailscaleIPs":["100.64.0.2"]}})";
            return R"({"Node":{"StableID":"nPC","User":7,"Addresses":["127.0.0.1/32"],"ComputedName":"pc"},"UserProfile":{"ID":7}})";
        };
        options.loopback = true;
        options.port = port;
        receiver = std::make_unique<Receiver>(std::move(options), machines, feed, [] {});
        CHECK(WaitFor([&] { return receiver->Status().state == ReceiverStatus::State::Waiting; }));
    }
    ~Other()
    {
        receiver = nullptr;
        RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
    }
    // How many pixels of the picture are far from `drawn`; -1 when black is shown.
    int FarOff(Size size, const std::vector<uint8_t>& drawn) const
    {
        int far_off = -1;
        feed.Picture(size, [&](const uint8_t* nv12) {
            far_off = 0;
            for (size_t i = 0; i < drawn.size(); i += 7) far_off += std::abs(drawn[i] - nv12[i]) > 60;
        });
        return far_off;
    }

    const std::wstring key = L"Software\\DeskCam-sender-tests-" + std::to_wstring(GetCurrentProcessId());
    const uint16_t port = uint16_t(40000 + GetCurrentProcessId() / 4 % 7000);
    Machines machines{ key };
    Feed feed;
    std::unique_ptr<Receiver> receiver;
};
}

TEST(the_apps_receiver_shows_what_the_app_sends)
{
    Other other(false);
    other.feed.InUse(k720);
    std::atomic<uint64_t> frame = 0;
    Pc pc(other.port, [&](Size size, std::vector<uint8_t>& nv12) { nv12 = Drawing(size, frame); return true; }, OnGpu);

    CHECK(WaitFor([&] { return pc.Is(State::Asking) && other.receiver->Status().question; }));
    CHECK_EQ(pc.Line(), "Waiting until other allows this PC");
    CHECK_EQ(pc.asked.load(), 0);
    other.receiver->Answer(other.receiver->Status().question, true);
    for (const Size size : { k720, k1080 }) {
        other.feed.InUse(size);
        for (const uint64_t n : { 5, 60, 100 }) {
            frame = n;
            const auto drawn = Drawing(size, n);
            CHECK(WaitFor([&] { const int off = other.FarOff(size, drawn); return off >= 0 && off < 200; }, kBusy));
        }
    }
    CHECK(pc.Is(State::Connected) && pc.sender->Status().inUse);

    other.feed.NotInUse();
    CHECK(WaitFor([&] { return !pc.sender->Status().inUse; }));
    other.feed.InUse(k720);
    CHECK(WaitFor([&] { return other.FarOff(k720, Drawing(k720, 100)) >= 0; }));

    pc.sender = nullptr;
    CHECK(WaitFor([&] { return winrt::to_string(other.receiver->Status().reason) == "pc stopped sending."; }));
    CHECK_EQ(other.FarOff(k720, Drawing(k720, 0)), -1);
}

TEST(the_apps_receiver_refuses_and_switches_off)
{
    Other other(false);
    {
        Pc pc(other.port);
        CHECK(WaitFor([&] { return other.receiver->Status().question != 0; }));
        other.receiver->Answer(other.receiver->Status().question, false);
        CHECK_EQ(pc.End(), "other does not allow this PC to send.");
    }
    other.machines.Add({ "nPC", "7", "pc" });
    other.receiver = nullptr;
    Pc nobody(other.port);
    CHECK_EQ(nobody.End(), "other refused, is off or does not have Receive on.");
}

int main(int count, char** words)
{
    winrt::init_apartment();
    winrt::check_hresult(MFStartup(MF_VERSION));
    const int result = check::RunAll(count > 1 ? words[1] : "");
    MFShutdown();
    return result;
}
