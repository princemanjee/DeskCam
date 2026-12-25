// The receiver against real connections on 127.0.0.1, with a stand-in for Tailscale. Needs no setup and
// shows nothing on screen.
#include "sender.h"

#include "app/feed.h"
#include "app/h264_decoder.h"
#include "app/machines.h"
#include "app/receiver.h"
#include "app/tailscale.h"
#include "check.h"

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
using State = ReceiverStatus::State;

namespace {
constexpr Size k720{ 1280, 720 };
constexpr Size k1080{ 1920, 1080 };
// Its own names, so that several runs can go on beside each other and beside a test copy of DeskCam.
const std::wstring kKey = L"Software\\DeskCam-receiver-tests-" + std::to_wstring(GetCurrentProcessId());
constexpr char kLoopback[] = "127.0.0.1";
const uint16_t kPort = uint16_t(20000 + GetCurrentProcessId() / 4 % 20000);
const fs::path kSamples = DESKCAM_SAMPLES;

bool WaitFor(const std::function<bool()>& ready, DWORD ms = 5000)
{
    for (const auto end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(5))
        if (ready()) return true;
    return ready();
}

Bytes Sample(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    CHECK(in);
    const std::string text{ std::istreambuf_iterator<char>(in), {} };
    return { text.begin(), text.end() };
}

// What the tailscale command says. A test can change it while the receiver runs.
struct Tailnet {
    std::string id = "nMAC", user = "7", curAddr = "10.0.0.2:41641";
    bool running = true, answers = true;
    std::vector<uint64_t> asked; // When it was asked for its status.
    std::mutex lock;

    std::optional<std::string> Answer(const std::wstring& arguments)
    {
        std::lock_guard hold(lock);
        if (arguments == L"status --json") asked.push_back(GetTickCount64());
        if (!answers) return std::nullopt;
        if (arguments == L"status --json")
            return std::string(R"({"BackendState":")") + (running ? "Running" : "Stopped")
                + R"(","Self":{"ID":"nPC","UserID":7,"TailscaleIPs":["100.64.0.1"]},"Peer":{"k":{"ID":"nMAC","CurAddr":")" + curAddr + R"(","Relay":"fra"}}})";
        if (!arguments.starts_with(L"whois --json --proto tcp 127.0.0.1:")) return std::nullopt;
        return R"({"Node":{"StableID":")" + id + R"(","User":)" + user + R"(,"Addresses":["127.0.0.1/32"],"ComputedName":"mac"},"UserProfile":{"ID":)" + user + "}}";
    }
};

// A receiver as the app has it, with a camera that a test switches on and off.
struct Pc {
    explicit Pc(bool approved = true, std::function<void(ReceiverOptions&)> change = {}, bool tailscale = true)
    {
        tailnet.answers = tailscale;
        RegDeleteTreeW(HKEY_CURRENT_USER, kKey.c_str());
        if (approved) machines.Add({ "nMAC", "7", "mac" });
        ReceiverOptions options;
        options.tailscale = [this](const std::wstring& arguments, HANDLE) { return tailnet.Answer(arguments); };
        options.loopback = true;
        options.port = kPort;
        if (change) change(options);
        receiver = std::make_unique<Receiver>(std::move(options), machines, feed, [] {});
        CHECK(WaitFor([&] { return Is(tailscale ? State::Waiting : State::Off); }));
    }
    ~Pc()
    {
        receiver = nullptr;
        RegDeleteTreeW(HKEY_CURRENT_USER, kKey.c_str());
    }
    bool Is(State s) const { return receiver->Status().state == s; }
    std::string Reason() const { return winrt::to_string(receiver->Status().reason); }
    // Brightness in the middle of the top left quarter; -1 when black is shown.
    int Luma(Size size) const
    {
        int y = -1;
        feed.Picture(size, [&](const uint8_t* nv12) { y = nv12[size_t(size.height / 4) * size.width + size.width / 4]; });
        return y;
    }

    Tailnet tailnet;
    Machines machines{ kKey };
    Feed feed;
    std::unique_ptr<Receiver> receiver;
};

// The next message that is not a PING.
Message Get(Client& c, DWORD ms = 3000)
{
    for (const auto end = GetTickCount64() + ms; GetTickCount64() < end && !c.Ended();)
        if (const auto m = c.Next(100); m && m->type != MessageType::Ping) return *m;
    return {};
}

void Expect(Client& c, MessageType type, int line)
{
    const Message m = Get(c);
    if (m.type != type) check::Fail(__FILE__, line, "got message " + std::to_string(int(m.type)) + ", want " + std::to_string(int(type)));
}
#define EXPECT(client, type) Expect(client, MessageType::type, __LINE__)

// The reason of CLOSE. 0: closed without a word. -1: not closed.
int Closed(Client& c, DWORD ms = 3000)
{
    const auto end = GetTickCount64() + ms;
    while (GetTickCount64() < end && !c.Ended())
        if (const auto m = c.Next(50); m && m->type == MessageType::Close) return m->reason;
    return c.Ended() ? 0 : -1;
}

void LetIn(Client& c)
{
    CHECK(c.Connected());
    c.Send(HelloMessage());
    EXPECT(c, Welcome);
    EXPECT(c, Camera);
}

// The messages of a sample after its HELLO, without the CLOSE at its end.
Bytes Frames(const char* name)
{
    const Bytes all = Sample(kSamples / "to-receiver/good" / name);
    const Bytes close = CloseMessage(CloseReason::SwitchedOff);
    const bool closes = std::equal(close.begin(), close.end(), all.end() - ptrdiff_t(close.size()));
    return { all.begin() + 16, all.end() - ptrdiff_t(closes ? close.size() : 0) };
}
}

// Decoder

TEST(good_pictures_decode_to_the_grey_they_are_made_of)
{
    int files = 0;
    for (const auto& entry : fs::directory_iterator(kSamples / "to-receiver/good")) {
        if (entry.path().extension() != ".bin") continue;
        FeedReader reader(FeedReader::Side::Receiver);
        reader.AllowFrames();
        reader.Append(Sample(entry.path()));
        std::unique_ptr<H264Decoder> decoder;
        Size size;
        std::vector<uint8_t> nv12;
        while (const auto m = reader.Next()) {
            if (m->type != MessageType::Frame) continue;
            if (!decoder || size != m->size) decoder = std::make_unique<H264Decoder>(m->size);
            size = m->size;
            CHECK(decoder->Decode(m->data, m->time, nv12) || WaitFor([&] { return decoder->TakeLate(nv12); })); // One in, one out.
            CHECK_EQ(nv12.size(), size_t(Nv12Bytes(size)));
            const int luma = nv12[0];
            CHECK(luma == 138 || luma == 118);
            if (size == k1080) CHECK_EQ(luma, 118);
            const size_t pixels = size_t(size.width) * size.height;
            CHECK(std::all_of(nv12.begin(), nv12.begin() + ptrdiff_t(pixels), [&](uint8_t v) { return v == luma; }));
            CHECK(std::all_of(nv12.begin() + ptrdiff_t(pixels), nv12.end(), [](uint8_t v) { return v == 128; }));
        }
        ++files;
    }
    CHECK(files > 0);
}

TEST(a_moving_picture_arrives_as_it_was_drawn_in_both_sizes)
{
    for (const Size size : { k720, k1080 }) {
        Encoder encoder(size);
        H264Decoder decoder(size);
        std::vector<uint8_t> nv12;
        for (uint64_t frame = 0; frame < 40; ++frame) {
            bool key = false;
            const auto drawn = Drawing(size, frame);
            const Bytes data = encoder.Encode(drawn, frame, key);
            CHECK(key || frame > 0);
            CHECK(decoder.Decode(data, frame * 33'333, nv12) || WaitFor([&] { return decoder.TakeLate(nv12); }));
            int far_off = 0; // The bar in the wrong place, or a shifted row, would be thousands.
            for (size_t i = 0; i < drawn.size(); i += 7) far_off += std::abs(drawn[i] - nv12[i]) > 60;
            if (far_off > 200) check::Fail(__FILE__, __LINE__, "frame " + std::to_string(frame) + ": " + std::to_string(far_off) + " pixels are far off");
        }
    }
}

// Tailscale's command

TEST(a_command_gives_its_answer_and_a_failed_or_missing_one_gives_none)
{
    const winrt::handle cancel{ CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    const auto stand_in = TailscaleCommand(ProgramFolder() + L"deskcam_test_sender.exe");
    const auto status = stand_in(L"status --json", cancel.get());
    CHECK(status && Json::Parse(*status));
    CHECK(!stand_in(L"whois --json --proto tcp 100.64.0.2:5", cancel.get()));
    CHECK(!TailscaleCommand(ProgramFolder() + L"no such program.exe")(L"status", cancel.get()));
}

TEST(a_command_that_hangs_is_ended)
{
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    const auto hangs = TailscaleCommand(std::wstring(system) + L"\\ping.exe");
    const winrt::handle cancel{ CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    const auto begin = GetTickCount64();
    std::jthread canceller([&] { Sleep(300); SetEvent(cancel.get()); });
    CHECK(!hangs(L"-n 30 127.0.0.1", cancel.get()));
    CHECK(GetTickCount64() - begin < 2000);
    ResetEvent(cancel.get());
    const auto again = GetTickCount64();
    CHECK(!hangs(L"-n 30 127.0.0.1", cancel.get()));
    CHECK(GetTickCount64() - again >= 4900 && GetTickCount64() - again < 7000);
}

// Consent

TEST(nothing_listens_before_and_after)
{
    CHECK(!Client(kLoopback, kPort).Connected());
    {
        Pc pc;
        CHECK(Client(kLoopback, kPort).Connected());
    }
    CHECK(!Client(kLoopback, kPort).Connected());
}

TEST(without_tailscale_nothing_listens_and_it_looks_again_every_3_seconds)
{
    CHECK(HasAddress(kLoopback));
    CHECK(!HasAddress("192.0.2.1")); // Kept free for examples: no PC has it.

    std::atomic<bool> there = true;
    Pc pc(true, [&](ReceiverOptions& o) { o.hasAddress = [&](const std::string&) { return there.load(); }; }, false);
    const auto off = [&] {
        CHECK(pc.Is(State::Off));
        const auto lines = StatusLines(pc.receiver->Status());
        CHECK_EQ(lines.size(), size_t(2));
        CHECK(lines[0] == L"Cannot receive now");
        CHECK(lines[1] == L"Black: Tailscale is not running or not connected.");
        CHECK_EQ(ListeningPorts(GetCurrentProcessId()), 0);
    };
    const auto asked = [&] {
        std::lock_guard hold(pc.tailnet.lock);
        return pc.tailnet.asked;
    };
    off(); // The command gives no answer: not installed, or its service does not run.
    {
        std::lock_guard hold(pc.tailnet.lock);
        pc.tailnet.answers = true;
        pc.tailnet.running = false; // Now it answers that it is switched off.
    }
    CHECK(WaitFor([&] { return asked().size() == 2; }));
    Sleep(100);
    off();
    {
        std::lock_guard hold(pc.tailnet.lock);
        pc.tailnet.running = true;
    }
    CHECK(WaitFor([&] { return pc.Is(State::Waiting); }));
    CHECK_EQ(ListeningPorts(GetCurrentProcessId()), 1);
    const auto times = asked();
    CHECK_EQ(times.size(), size_t(3));
    for (size_t i = 1; i < times.size(); ++i) {
        std::printf("      looked again after %llu ms\n", times[i] - times[i - 1]);
        CHECK(times[i] - times[i - 1] >= 2900 && times[i] - times[i - 1] < 5000);
    }

    // It goes while a machine is connected.
    Client c(kLoopback, kPort);
    LetIn(c);
    {
        std::lock_guard hold(pc.tailnet.lock);
        pc.tailnet.answers = false;
    }
    there = false;
    CHECK_EQ(Closed(c, 5000), 0);
    CHECK(WaitFor([&] { return pc.Is(State::Off); }));
    off();
}

TEST(a_new_machine_is_asked_about_once)
{
    Pc pc(false);
    {
        Client c(kLoopback, kPort);
        c.Send(HelloMessage());
        EXPECT(c, Wait);
        CHECK(WaitFor([&] { return pc.Is(State::Asking); }));
        const auto status = pc.receiver->Status();
        CHECK(status.name == L"mac");
        pc.receiver->Answer(status.question + 1, true); // An answer to another question.
        Sleep(100);
        CHECK(pc.Is(State::Asking));
        pc.receiver->Answer(status.question, true);
        EXPECT(c, Welcome);
        EXPECT(c, Camera);
        CHECK(WaitFor([&] { return pc.Is(State::Connected); }));
    }
    CHECK(WaitFor([&] { return pc.Is(State::Waiting); }));
    Client again(kLoopback, kPort);
    LetIn(again);
}

TEST(a_refused_machine_is_not_asked_about_again)
{
    Pc pc(false);
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    EXPECT(c, Wait);
    CHECK(WaitFor([&] { return pc.Is(State::Asking); }));
    pc.receiver->Answer(pc.receiver->Status().question, false);
    CHECK_EQ(Closed(c), 3);
    CHECK(!pc.machines.Has("nMAC", "7"));
    Client again(kLoopback, kPort);
    again.Send(HelloMessage());
    CHECK_EQ(Closed(again), 3);
    CHECK(!pc.Is(State::Asking));
}

TEST(an_unanswered_question_ends)
{
    Pc pc(false, [](ReceiverOptions& o) { o.approval = 300; });
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    EXPECT(c, Wait);
    CHECK_EQ(Closed(c), 4);
}

TEST(an_approval_counts_only_for_the_same_tailscale_user)
{
    Pc pc(false);
    pc.machines.Add({ "nMAC", "8", "mac" });
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    EXPECT(c, Wait);
}

TEST(a_removed_machine_is_closed)
{
    Pc pc;
    Client c(kLoopback, kPort);
    LetIn(c);
    CHECK_EQ(pc.machines.All().size(), size_t(1));
    pc.receiver->Forget("nMAC");
    CHECK_EQ(Closed(c), 3);
    CHECK(pc.machines.All().empty());
}

TEST(a_stranger_is_closed_without_a_byte)
{
    Pc pc;
    pc.tailnet.user = "8";
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    CHECK_EQ(Closed(c), 0);
    CHECK(WaitFor([&] { return pc.Reason().find("another Tailscale user") != std::string::npos; }));
}

TEST(a_machine_that_stops_being_mine_is_closed)
{
    Pc pc(true, [](ReceiverOptions& o) { o.firstRecheck = o.recheck = 200; });
    Client c(kLoopback, kPort);
    LetIn(c);
    Sleep(500);
    CHECK(pc.Is(State::Connected)); // It was checked again and is still mine.
    {
        std::lock_guard hold(pc.tailnet.lock);
        pc.tailnet.running = false;
    }
    CHECK_EQ(Closed(c), 0);
}

TEST(a_second_sender_is_told_that_there_is_one)
{
    Pc pc;
    Client first(kLoopback, kPort);
    LetIn(first);
    {
        std::lock_guard hold(pc.tailnet.lock);
        pc.tailnet.id = "nOTHERMAC";
    }
    Client second(kLoopback, kPort);
    second.Send(HelloMessage());
    CHECK_EQ(Closed(second), 5);
    CHECK(pc.Is(State::Connected));
}

TEST(a_machine_that_comes_back_takes_the_place_of_its_old_connection)
{
    Pc pc;
    pc.feed.InUse(k720);
    Client old(kLoopback, kPort); // Its network broke: it is still open here.
    LetIn(old);
    old.Send(Frames("720p.bin"));
    CHECK(WaitFor([&] { return pc.Luma(k720) == 138; }));
    Client again(kLoopback, kPort);
    LetIn(again);
    CHECK_EQ(Closed(old), 5);
    CHECK_EQ(pc.Luma(k720), -1);
    again.Send(Frames("720p.bin"));
    CHECK(WaitFor([&] { return pc.Luma(k720) == 138; }));
    CHECK(pc.Is(State::Connected));
}

// The picture

TEST(the_camera_and_the_picture_go_through)
{
    Pc pc;
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    EXPECT(c, Welcome);
    Message camera = Get(c);
    CHECK(camera.type == MessageType::Camera && !camera.flag && camera.size == k720);

    pc.feed.InUse(k720);
    camera = Get(c);
    CHECK(camera.type == MessageType::Camera && camera.flag && camera.size == k720);
    CHECK_EQ(pc.Luma(k720), -1);
    c.Send(Frames("720p.bin"));
    CHECK(WaitFor([&] { return pc.Luma(k720) == 138; }));
    CHECK(WaitFor([&] { return pc.receiver->Status().inUse; }));

    pc.feed.InUse(k1080);
    camera = Get(c);
    CHECK(camera.type == MessageType::Camera && camera.flag && camera.size == k1080);
    CHECK_EQ(pc.Luma(k720), -1);

    pc.feed.NotInUse();
    camera = Get(c);
    CHECK(camera.type == MessageType::Camera && !camera.flag);
}

TEST(frames_of_before_a_change_are_dropped)
{
    Pc pc;
    pc.feed.InUse(k1080);
    Client c(kLoopback, kPort);
    LetIn(c);
    const Bytes frames = Frames("720p.bin"); // Good, but not in the wanted size.
    c.Send(frames);
    Sleep(300);
    CHECK(pc.Luma(k720) == -1 && pc.Luma(k1080) == -1);
    CHECK(!c.Ended());
}

TEST(the_drawing_is_shown_live_and_ends_black_with_a_reason)
{
    Pc pc;
    pc.feed.InUse(k720);
    std::atomic<bool> stop = false;
    int result = -2;
    std::thread sender([&] {
        winrt::init_apartment();
        result = SendDrawing(kLoopback, kPort, stop, [](const std::string&) {});
        winrt::uninit_apartment();
    });
    const bool shown = WaitFor([&] { return pc.Luma(k720) > 0; });
    const unsigned first = pc.feed.Version();
    Sleep(2000);
    const unsigned pictures = pc.feed.Version() - first;
    std::printf("      %.1f pictures a second\n", pictures / 2.0);
    pc.feed.InUse(k1080);
    const bool larger = WaitFor([&] { return pc.Luma(k1080) > 0; });
    stop = true;
    sender.join();
    CHECK(shown);
    CHECK(pictures > 40);
    CHECK(larger);
    CHECK_EQ(result, 0);
    CHECK(WaitFor([&] { return pc.Is(State::Waiting); }));
    CHECK_EQ(pc.Luma(k1080), -1);
    CHECK_EQ(pc.Reason(), "mac stopped sending.");
}

TEST(a_picture_that_cannot_be_decoded_asks_for_a_key_frame_and_then_ends)
{
    Pc pc;
    pc.feed.InUse(k720);
    Client c(kLoopback, kPort);
    LetIn(c);
    // The parameter sets of a good frame, and nonsense for the picture: it passes the reader.
    Encoder encoder(k720);
    bool key = false;
    Bytes data = encoder.Encode(Drawing(k720, 0), 0, key);
    size_t picture = 0;
    for (size_t i = 0; i + 3 < data.size() && !picture; ++i)
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1 && (data[i + 3] & 31) == 5) picture = i + 4;
    data.resize(picture);
    data.insert(data.end(), 400, 0xFF);
    int result = -1, asked = 0;
    for (uint64_t time = 1; time < 200 && result < 0 && !c.Ended(); ++time) {
        c.Send(FrameMessage(time, k720, true, data));
        // Ten without a picture are one failure. Then it asks, unless the next key frame is there already: a busy PC
        // may read several at once. So that one waits until it was asked for.
        const bool wait = time == 10 && !asked;
        for (const auto end = GetTickCount64() + (wait ? 30'000 : 50); GetTickCount64() < end && !(wait && asked) && !c.Ended();)
            if (const auto m = c.Next(10)) {
                asked += m->type == MessageType::Key;
                if (m->type == MessageType::Close) result = m->reason;
            }
    }
    std::printf("      asked %d times, then CLOSE %d\n", asked, result);
    CHECK(asked >= 1);
    CHECK_EQ(result, 8);
    // CLOSE goes out before the receiver has stored why.
    WaitFor([&] { return !pc.Reason().empty(); });
    CHECK_EQ(pc.Reason(), "The picture of mac could not be decoded.");
    CHECK_EQ(pc.Luma(k720), -1);
}

TEST(a_lost_connection_is_black_with_a_reason)
{
    for (const bool reset : { false, true }) {
        Pc pc;
        pc.feed.InUse(k720);
        Client c(kLoopback, kPort);
        LetIn(c);
        c.Send(Frames("720p.bin"));
        CHECK(WaitFor([&] { return pc.Luma(k720) == 138; }));
        reset ? c.Reset() : c.Close();
        CHECK(WaitFor([&] { return pc.Is(State::Waiting); }));
        CHECK_EQ(pc.Luma(k720), -1);
        CHECK_EQ(pc.Reason(), "The connection to mac was lost.");
    }
}

TEST(a_stranger_does_not_hide_why_the_picture_ended)
{
    Pc pc;
    {
        Client c(kLoopback, kPort);
        LetIn(c);
    }
    CHECK(WaitFor([&] { return pc.Is(State::Waiting); }));
    pc.tailnet.user = "8";
    Client stranger(kLoopback, kPort);
    CHECK_EQ(Closed(stranger), 0);
    CHECK_EQ(pc.Reason(), "The connection to mac was lost.");
}

// Time

TEST(silence_on_either_side)
{
    constexpr uint64_t kLimit = 1500;
    Pc pc(true, [](ReceiverOptions& o) { o.ping = 100; o.silence = kLimit; });
    Client c(kLoopback, kPort);
    LetIn(c);
    // Five pings within one second, and connected for longer than the limit. A busy PC can spoil any one
    // second, so this waits for a second that has them. It speaks more often than the receiver, whose clock
    // it wakes: speaking every 100 ms too, the two missed each other and 5 in a second was the most.
    const auto begin = GetTickCount64();
    std::vector<uint64_t> pings;
    const auto five_in_a_second = [&] {
        for (size_t i = 4; i < pings.size(); ++i)
            if (pings[i] - pings[i - 4] <= 1000) return true;
        return false;
    };
    while (!five_in_a_second() || GetTickCount64() < begin + kLimit * 4 / 3) {
        CHECK(GetTickCount64() < begin + 15'000);
        if (const auto m = c.Next(20); m && m->type == MessageType::Ping) pings.push_back(GetTickCount64());
        CHECK(!c.Ended());
        c.Send(PingMessage());
    }
    CHECK(pings.size() >= 3); // The receiver looks at the clock 4 times a second.
    CHECK(pc.Is(State::Connected));
    const auto silent = GetTickCount64();
    CHECK_EQ(Closed(c, 10'000), 7);
    CHECK(GetTickCount64() - silent >= kLimit - 100); // Not before its time.
}

TEST(no_hello_in_time_is_closed_without_a_byte)
{
    Pc pc(true, [](ReceiverOptions& o) { o.hello = 300; });
    Client c(kLoopback, kPort);
    CHECK_EQ(Closed(c), 0);
}

TEST(sleep_and_the_switch_tell_the_sender)
{
    Pc pc;
    {
        Client c(kLoopback, kPort);
        LetIn(c);
        pc.receiver->Sleep();
        CHECK_EQ(Closed(c), 9);
        pc.receiver->Wake();
    }
    CHECK(WaitFor([&] { return pc.Is(State::Waiting); }));
    Client c(kLoopback, kPort);
    LetIn(c);
    std::thread off([&] { pc.receiver = nullptr; });
    const int reason = Closed(c);
    c.Close();
    off.join();
    CHECK_EQ(reason, 1);
}

// The menu

TEST(the_menu_says_direct_or_relayed_and_follows_it)
{
    Pc pc(true, [](ReceiverOptions& o) { o.firstRecheck = o.recheck = 100; });
    Client c(kLoopback, kPort);
    LetIn(c);
    pc.feed.InUse(k720);
    const auto line = [&] { return winrt::to_string(StatusLines(pc.receiver->Status()).front()); };
    CHECK(WaitFor([&] { return line() == "Receiving from mac (direct)"; }));
    {
        std::lock_guard hold(pc.tailnet.lock);
        pc.tailnet.curAddr = "";
    }
    CHECK(WaitFor([&] { return line() == "Receiving from mac (relayed, slower)"; }));
}

TEST(a_name_from_elsewhere_fits_in_one_line)
{
    CHECK(ShownName("mac\r\n\tx") == L"macx");
    CHECK(ShownName("a\xE2\x80\xAE" "b") == L"ab"); // Right-to-left override.
    CHECK(ShownName("") == L"A machine without a name");
    CHECK_EQ(ShownName(std::string(500, 'x')).size(), size_t(40));
}

// Bad input

TEST(every_bad_sample_is_refused_and_the_receiver_stays)
{
    Pc pc;
    pc.feed.InUse(k720);
    int count = 0;
    for (const auto& entry : fs::directory_iterator(kSamples / "to-receiver/bad")) {
        if (entry.path().extension() != ".bin") continue;
        const Bytes sample = Sample(entry.path());
        auto text = entry.path();
        std::string want;
        std::ifstream lines(text.replace_extension(".txt"));
        std::string first;
        for (std::string line; std::getline(lines, line);) {
            if (first.empty()) first = line;
            want = line;
        }
        const bool greeted = first.starts_with("hello");
        const std::string error = want.substr(want.find(' ') + 1);

        CHECK(WaitFor([&] { return pc.Is(State::Waiting); }));
        Client c(kLoopback, kPort);
        CHECK(c.Connected());
        const size_t hello = greeted ? 16 : sample.size();
        c.Send({ sample.begin(), sample.begin() + ptrdiff_t(hello) });
        int reason;
        if (greeted) {
            EXPECT(c, Welcome);
            EXPECT(c, Camera);
            c.Send({ sample.begin() + ptrdiff_t(hello), sample.end() });
        }
        if (error == "cut-short") {
            c.Close();
            reason = 0;
        } else {
            reason = Closed(c);
        }
        const int expected = error == "cut-short" ? 0 : error == "version" ? 2 : greeted ? 6 : 0;
        if (reason != expected)
            check::Fail(__FILE__, __LINE__, entry.path().filename().string() + ": closed with " + std::to_string(reason) + ", want " + std::to_string(expected));
        ++count;
    }
    std::printf("      %d samples\n", count);
    CHECK(count > 20);

    Client good(kLoopback, kPort);
    LetIn(good);
    good.Send(Frames("720p.bin"));
    CHECK(WaitFor([&] { return pc.Luma(k720) == 138; }));
}

int main(int count, char** words)
{
    winrt::init_apartment();
    winrt::check_hresult(MFStartup(MF_VERSION));
    const int result = check::RunAll(count > 1 ? words[1] : "");
    MFShutdown();
    return result;
}
