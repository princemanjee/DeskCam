// The receiver against real connections on 127.0.0.1, with a stand-in for Tailscale. As tests/receiver_tests.cpp for
// Windows. Needs no screen, no camera and no message bus.
#include "../../tests/check.h"
#include "machines.h"
#include "receiver.h"
#include "sender.h"
#include "tailscale.h"

#include <QCoreApplication>
#include <QSettings>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace deskcam;
using namespace deskcam::testing;
using namespace std::chrono_literals;
using State = ReceiverStatus::State;

namespace {
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };
// Its own names, so that several runs can go on beside each other and beside a test copy of DeskCam.
const QString kSettings = QStringLiteral("DeskCam-receiver-tests-%1").arg(getpid());
constexpr char kLoopback[] = "127.0.0.1";
const uint16_t kPort = uint16_t(20000 + getpid() * 2 % 20000);
const fs::path kSamples = DESKCAM_SAMPLES;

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

Bytes Sample(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    CHECK(in);
    const std::string text{ std::istreambuf_iterator<char>(in), {} };
    return { text.begin(), text.end() };
}

// On how many TCP ports this process listens, at any address: its sockets, looked up in what the kernel lists.
int ListeningPorts()
{
    std::map<std::string, bool> mine;
    std::error_code gone; // The handle that reads the folder.
    for (const auto& handle : fs::directory_iterator("/proc/self/fd")) {
        const std::string to = fs::read_symlink(handle.path(), gone).string();
        if (to.starts_with("socket:[")) mine[to.substr(8, to.size() - 9)] = true;
    }
    int found = 0;
    for (const char* list : { "/proc/net/tcp", "/proc/net/tcp6" }) {
        std::ifstream in(list);
        std::string line;
        std::getline(in, line);
        while (std::getline(in, line)) {
            std::istringstream words(line);
            std::string word[10];
            for (auto& w : word) words >> w;
            found += word[3] == "0A" && mine.contains(word[9]);
        }
    }
    return found;
}

// What the tailscale command says. A test can change it while the receiver runs.
struct Tailnet {
    std::string id = "nMAC", user = "7", curAddr = "10.0.0.2:41641";
    bool running = true, answers = true;
    std::vector<int64_t> asked; // When it was asked for its status.
    std::mutex lock;

    std::optional<std::string> Answer(const QStringList& arguments)
    {
        const std::lock_guard hold(lock);
        const std::string question = arguments.join(QLatin1Char(' ')).toStdString();
        if (question == "status --json") asked.push_back(Milliseconds());
        if (!answers) return std::nullopt;
        if (question == "status --json")
            return std::string(R"({"BackendState":")") + (running ? "Running" : "Stopped")
                + R"(","Self":{"ID":"nPC","UserID":7,"TailscaleIPs":["100.64.0.1"]},"Peer":{"k":{"ID":"nMAC","CurAddr":")" + curAddr + R"(","Relay":"fra"}}})";
        if (!question.starts_with("whois --json --proto tcp 127.0.0.1:")) return std::nullopt;
        return R"({"Node":{"StableID":")" + id + R"(","User":)" + user + R"(,"Addresses":["127.0.0.1/32"],"ComputedName":"mac"},"UserProfile":{"ID":)" + user + "}}";
    }
    template <class F> void Change(F how)
    {
        const std::lock_guard hold(lock);
        how(*this);
    }
};

// A receiver as the app has it, with a camera that a test switches on and off.
struct Computer {
    explicit Computer(bool approved = true, std::function<void(ReceiverOptions&)> change = {}, bool tailscale = true)
    {
        tailnet.answers = tailscale;
        Clear();
        if (approved) machines.Add({ "nMAC", "7", "mac" });
        ReceiverOptions options;
        options.tailscale = [this](const QStringList& arguments, const std::atomic<bool>&) { return tailnet.Answer(arguments); };
        options.loopback = true;
        options.port = kPort;
        if (change) change(options);
        receiver = std::make_unique<Receiver>(std::move(options), machines, [this](std::shared_ptr<const Finished> picture) {
            const std::lock_guard hold(lock);
            shown = std::move(picture), ++pictures;
        }, [] {});
        CHECK(WaitFor([&] { return Is(tailscale ? State::Waiting : State::Off); }));
    }
    ~Computer()
    {
        receiver = nullptr;
        Clear();
    }
    static void Clear()
    {
        QSettings settings(QStringLiteral("DeskCam"), kSettings);
        settings.clear();
        settings.sync();
        fs::remove(settings.fileName().toStdString());
    }
    bool Is(State s) const { return receiver->Status().state == s; }
    std::string Reason() const { return receiver->Status().reason.toStdString(); }
    std::string Line() const { return StatusLines(receiver->Status()).first().toStdString(); }
    void Use(Size size) { receiver->SetCamera({ size, true }); }
    // Brightness in the middle of the top left quarter; -1 when black is shown.
    int Luma(Size size)
    {
        const std::lock_guard hold(lock);
        if (!shown || !(shown->size == size)) return -1;
        CHECK_EQ(shown->i420.size(), size_t(size.width) * size.height * 3 / 2);
        return shown->i420[size_t(size.height / 4) * size.width + size.width / 4];
    }
    int Pictures()
    {
        const std::lock_guard hold(lock);
        return pictures;
    }

    Tailnet tailnet;
    Machines machines{ kSettings };
    std::mutex lock;
    std::shared_ptr<const Finished> shown;
    int pictures = 0;
    std::unique_ptr<Receiver> receiver;
};

// The next message that is not a PING.
Message Get(Client& c, int64_t ms = kBusy)
{
    for (const auto end = Milliseconds() + ms; Milliseconds() < end && !c.Ended();)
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
int Closed(Client& c, int64_t ms = kBusy)
{
    const auto end = Milliseconds() + ms;
    while (Milliseconds() < end && !c.Ended())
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
    int frames = 0;
    for (const auto& entry : fs::directory_iterator(kSamples / "to-receiver/good")) {
        if (entry.path().extension() != ".bin") continue;
        FeedReader reader(FeedReader::Side::Receiver);
        reader.AllowFrames();
        reader.Append(Sample(entry.path()));
        std::unique_ptr<H264Decoder> decoder;
        Size size;
        std::vector<uint8_t> i420;
        while (const auto m = reader.Next()) {
            if (m->type != MessageType::Frame) continue;
            if (!decoder || !(size == m->size)) decoder = std::make_unique<H264Decoder>(m->size);
            size = m->size;
            CHECK(decoder->Decode(m->data, i420)); // One in, one out.
            const size_t pixels = size_t(size.width) * size.height;
            CHECK_EQ(i420.size(), pixels * 3 / 2);
            const int luma = i420[0];
            CHECK(luma == 138 || luma == 118);
            if (size == k1080) CHECK_EQ(luma, 118);
            CHECK(std::all_of(i420.begin(), i420.begin() + ptrdiff_t(pixels), [&](uint8_t v) { return v == luma; }));
            CHECK(std::all_of(i420.begin() + ptrdiff_t(pixels), i420.end(), [](uint8_t v) { return v == 128; }));
            ++frames;
        }
    }
    CHECK(frames > 5);
}

TEST(each_picture_comes_out_at_once_as_it_was_drawn_in_every_profile_and_size)
{
    for (const Profile profile : { Profile::Baseline, Profile::Main, Profile::High })
        for (const Size size : { k720, k1080 }) {
            Encoder encoder(size, profile);
            H264Decoder decoder(size);
            std::vector<uint8_t> i420;
            int64_t longest = 0, all = 0;
            for (uint64_t frame = 0; frame < 90; ++frame) {
                bool key = false;
                const auto drawn = Drawing(size, frame);
                const Bytes data = encoder.Encode(drawn, frame, key);
                CHECK_EQ(key, frame == 0);
                const auto start = std::chrono::steady_clock::now();
                CHECK(decoder.Decode(data, i420));
                const auto took = (std::chrono::steady_clock::now() - start) / 1us;
                longest = std::max<int64_t>(longest, took), all += took;
                int far_off = 0; // The bar in the wrong place, as of the frame before, would be thousands.
                for (size_t i = 0; i < drawn.size(); i += 7) far_off += std::abs(drawn[i] - i420[i]) > 60;
                if (far_off > 200) check::Fail(__FILE__, __LINE__, "frame " + std::to_string(frame) + ": " + std::to_string(far_off) + " pixels are far off");
            }
            std::printf("      profile %d, height %u: %.1f ms, %.1f at worst\n", int(profile), size.height, double(all) / 90'000, double(longest) / 1000);
        }
}

// 3 seconds of the same drawing from the Mac app's sender, recorded. OpenH264 does not follow every stream that is
// allowed: with long-term reference pictures it smears the picture and reports nothing.
TEST(the_pictures_of_the_macs_encoder_come_out_as_they_were_drawn)
{
    for (const Size size : { k720, k1080 }) {
        FeedReader reader(FeedReader::Side::Receiver);
        reader.AllowFrames();
        reader.Append(Sample(fs::path(DESKCAM_RECORDINGS) / (size == k720 ? "mac-720p.bin" : "mac-1080p.bin")));
        H264Decoder decoder(size);
        std::vector<uint8_t> i420;
        int frames = 0;
        uint64_t drawing = 0; // The sender leaves out a picture at times, never goes back.
        while (const auto m = reader.Next()) {
            if (m->type != MessageType::Frame) continue;
            CHECK(decoder.Decode(m->data, i420));
            const auto isDrawing = [&](uint64_t which) {
                const auto drawn = Drawing(size, which);
                int far_off = 0;
                for (size_t i = 0; i < drawn.size(); i += 7) far_off += std::abs(drawn[i] - i420[i]) > 60;
                return far_off <= 200;
            };
            for (const uint64_t last = drawing + 30; !isDrawing(drawing); ++drawing) CHECK(drawing < last);
            ++drawing, ++frames;
        }
        CHECK(frames > 80);
    }
}

TEST(a_picture_in_another_size_is_an_error)
{
    Encoder encoder(k720);
    bool key = false;
    const Bytes data = encoder.Encode(Drawing(k720, 0), 0, key);
    H264Decoder decoder(k1080);
    std::vector<uint8_t> i420;
    bool thrown = false;
    try {
        decoder.Decode(data, i420);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    CHECK(thrown);
}

// Tailscale's command

TEST(a_command_gives_its_answer_and_a_failed_or_missing_one_gives_none)
{
    const std::atomic<bool> cancel = false;
    const auto stand_in = TailscaleCommand(QStringLiteral(DESKCAM_TEST_SENDER));
    const auto status = stand_in({ QStringLiteral("status"), QStringLiteral("--json") }, cancel);
    CHECK(status && Json::Parse(*status));
    CHECK(!stand_in({ QStringLiteral("whois"), QStringLiteral("100.64.0.2:5") }, cancel));
    CHECK(!TailscaleCommand(QStringLiteral("/no/such/program"))({ QStringLiteral("status") }, cancel));
    // Not through a shell, and the words stay apart.
    CHECK_EQ(*TailscaleCommand(QStringLiteral("/usr/bin/printf"))({ QStringLiteral("%s|"), QStringLiteral("a b"), QStringLiteral("$HOME;") }, cancel),
             std::string("a b|$HOME;|"));
}

TEST(a_command_that_hangs_is_ended)
{
    const auto hangs = TailscaleCommand(QStringLiteral("/usr/bin/sleep"));
    std::atomic<bool> cancel = false;
    const auto begin = Milliseconds();
    std::thread canceller([&] { Pause(300), cancel = true; });
    const bool cancelled = !hangs({ QStringLiteral("30") }, cancel);
    canceller.join();
    CHECK(cancelled);
    CHECK(Milliseconds() - begin < 2000);
    cancel = false;
    const auto again = Milliseconds();
    CHECK(!hangs({ QStringLiteral("30") }, cancel));
    CHECK(Milliseconds() - again >= 4900 && Milliseconds() - again < 7000);
}

// The list of machines

TEST(allowed_machines_are_kept_by_id_and_user)
{
    Computer::Clear();
    const Machines machines(kSettings);
    CHECK(machines.All().empty());
    machines.Add({ "nA", "1", "one" });
    machines.Add({ "nB", "9007199254740993", "na\"me\\ [x] \xC3\xA9; =%" }); // An id that a double cannot hold.
    machines.Add({ "nA", "2", "one again" });
    const auto all = Machines(kSettings).All();
    CHECK_EQ(all.size(), size_t(2));
    CHECK(machines.Has("nA", "2") && !machines.Has("nA", "1"));
    CHECK(machines.Has("nB", "9007199254740993") && !machines.Has("nB", "9007199254740992"));
    CHECK_EQ(all[0].name, std::string("na\"me\\ [x] \xC3\xA9; =%"));
    machines.Remove("nB");
    CHECK(!machines.Has("nB", "9007199254740993") && machines.Has("nA", "2"));
    machines.Remove("nA");
    CHECK(QSettings(QStringLiteral("DeskCam"), kSettings).allKeys().isEmpty());
    Computer::Clear();
}

// Consent

TEST(nothing_listens_before_and_after)
{
    CHECK(!Client(kLoopback, kPort).Connected());
    {
        Computer here;
        CHECK(Client(kLoopback, kPort).Connected());
        CHECK_EQ(ListeningPorts(), 1);
    }
    CHECK(!Client(kLoopback, kPort).Connected());
    CHECK_EQ(ListeningPorts(), 0);
}

TEST(it_can_be_switched_on_again_right_after_a_connection)
{
    for (int i = 0; i < 3; ++i) {
        std::unique_ptr<Client> c;
        {
            Computer here;
            c = std::make_unique<Client>(kLoopback, kPort);
            LetIn(*c);
        } // It ends the connection first, so the system keeps the port for a while,
        CHECK_EQ(Closed(*c), 1); // unless something is left unread.
    }
}

TEST(a_port_in_use_is_said)
{
    Computer first;
    ReceiverOptions options;
    options.tailscale = [&](const QStringList& arguments, const std::atomic<bool>&) { return first.tailnet.Answer(arguments); };
    options.loopback = true;
    options.port = kPort;
    Receiver second(std::move(options), first.machines, [](auto) {}, [] {});
    CHECK(WaitFor([&] { return second.Status().state == State::Off; }));
    CHECK_EQ(StatusLines(second.Status()).join(QLatin1Char('\n')).toStdString(),
             "Cannot receive now\nBlack: Another program uses port " + std::to_string(kPort) + ".");
}

TEST(only_the_address_of_tailscale_is_listened_on)
{
    // Without the test's loopback it takes the address that Tailscale names, which this computer does not have.
    Computer here;
    ReceiverOptions options;
    options.tailscale = [&](const QStringList& arguments, const std::atomic<bool>&) { return here.tailnet.Answer(arguments); };
    options.port = uint16_t(kPort + 1);
    Receiver real(std::move(options), here.machines, [](auto) {}, [] {});
    CHECK(WaitFor([&] { return real.Status().state == State::Off; }));
    CHECK(real.Status().reason.startsWith(QStringLiteral("DeskCam cannot listen (")));
    CHECK(!Client(kLoopback, uint16_t(kPort + 1)).Connected());
    CHECK_EQ(ListeningPorts(), 1);
}

TEST(without_tailscale_nothing_listens_and_it_looks_again_every_3_seconds)
{
    CHECK(HasAddress(kLoopback));
    CHECK(!HasAddress("192.0.2.1")); // Kept free for examples: no computer has it.

    std::atomic<bool> there = true;
    Computer here(true, [&](ReceiverOptions& o) { o.hasAddress = [&](const std::string&) { return there.load(); }; }, false);
    const auto off = [&] {
        CHECK(here.Is(State::Off));
        CHECK_EQ(StatusLines(here.receiver->Status()).join(QLatin1Char('\n')).toStdString(),
                 std::string("Cannot receive now\nBlack: Tailscale is not running or not connected."));
        CHECK_EQ(ListeningPorts(), 0);
    };
    const auto asked = [&] {
        const std::lock_guard hold(here.tailnet.lock);
        return here.tailnet.asked;
    };
    off(); // The command gives no answer: not installed, or its service does not run.
    here.tailnet.Change([](Tailnet& t) { t.answers = true, t.running = false; }); // Now it says that it is switched off.
    CHECK(WaitFor([&] { return asked().size() == 2; }));
    Pause(100);
    off();
    here.tailnet.Change([](Tailnet& t) { t.running = true; });
    CHECK(WaitFor([&] { return here.Is(State::Waiting); }));
    CHECK_EQ(ListeningPorts(), 1);
    const auto times = asked();
    CHECK_EQ(times.size(), size_t(3));
    for (size_t i = 1; i < times.size(); ++i) CHECK(times[i] - times[i - 1] >= 2900 && times[i] - times[i - 1] < 5000);

    // It goes while a machine is connected.
    Client c(kLoopback, kPort);
    LetIn(c);
    here.tailnet.Change([](Tailnet& t) { t.answers = false; });
    there = false;
    CHECK_EQ(Closed(c), 0);
    CHECK(WaitFor([&] { return here.Is(State::Off); }));
    off();
}

TEST(a_new_machine_is_asked_about_once)
{
    Computer here(false);
    {
        Client c(kLoopback, kPort);
        c.Send(HelloMessage());
        EXPECT(c, Wait);
        CHECK(WaitFor([&] { return here.Is(State::Asking); }));
        const auto status = here.receiver->Status();
        CHECK_EQ(here.Line(), std::string("mac asks to send its picture"));
        here.receiver->Answer(status.question + 1, true); // An answer to another question.
        Pause(100);
        CHECK(here.Is(State::Asking));
        here.receiver->Answer(status.question, true);
        EXPECT(c, Welcome);
        EXPECT(c, Camera);
        CHECK(WaitFor([&] { return here.Is(State::Connected); }));
    }
    CHECK(WaitFor([&] { return here.Is(State::Waiting); }));
    Client again(kLoopback, kPort);
    LetIn(again);
}

TEST(a_refused_machine_is_not_asked_about_again)
{
    Computer here(false);
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    EXPECT(c, Wait);
    CHECK(WaitFor([&] { return here.Is(State::Asking); }));
    here.receiver->Answer(here.receiver->Status().question, false);
    CHECK_EQ(Closed(c), 3);
    CHECK(!here.machines.Has("nMAC", "7"));
    CHECK(WaitFor([&] { return here.Reason() == "You refused mac."; }));
    Client again(kLoopback, kPort);
    again.Send(HelloMessage());
    CHECK_EQ(Closed(again), 3);
    CHECK(!here.Is(State::Asking));
    CHECK(WaitFor([&] { return here.Reason() == "mac asked again after you refused it."; }));
}

TEST(an_unanswered_question_ends)
{
    Computer here(false, [](ReceiverOptions& o) { o.approval = 300; });
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    EXPECT(c, Wait);
    CHECK_EQ(Closed(c), 4);
    CHECK(WaitFor([&] { return here.Reason() == "Nobody answered whether mac may send its picture."; }));
}

TEST(an_approval_counts_only_for_the_same_tailscale_user)
{
    Computer here(false);
    here.machines.Add({ "nMAC", "8", "mac" });
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    EXPECT(c, Wait);
}

TEST(a_removed_machine_is_closed)
{
    Computer here;
    Client c(kLoopback, kPort);
    LetIn(c);
    CHECK_EQ(here.machines.All().size(), size_t(1));
    here.receiver->Forget("nMAC");
    CHECK_EQ(Closed(c), 3);
    CHECK(here.machines.All().empty());
    CHECK(WaitFor([&] { return here.Reason() == "You removed mac."; }));
}

TEST(a_stranger_is_closed_without_a_byte)
{
    Computer here;
    here.tailnet.Change([](Tailnet& t) { t.user = "8"; });
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    CHECK_EQ(Closed(c), 0);
    CHECK(WaitFor([&] { return here.Reason() == "A connection was refused: that machine is of another Tailscale user."; }));
}

TEST(a_machine_that_stops_being_mine_is_closed)
{
    Computer here(true, [](ReceiverOptions& o) { o.firstRecheck = o.recheck = 200; });
    Client c(kLoopback, kPort);
    LetIn(c);
    Pause(500);
    CHECK(here.Is(State::Connected)); // It was checked again and is still mine.
    here.tailnet.Change([](Tailnet& t) { t.running = false; });
    CHECK_EQ(Closed(c), 0);
    CHECK(WaitFor([&] { return here.Reason() == "Tailscale no longer says that mac is yours."; }));
}

TEST(a_second_sender_is_told_that_there_is_one)
{
    Computer here;
    Client first(kLoopback, kPort);
    LetIn(first);
    here.tailnet.Change([](Tailnet& t) { t.id = "nOTHERMAC"; });
    Client second(kLoopback, kPort);
    second.Send(HelloMessage());
    CHECK_EQ(Closed(second), 5);
    CHECK(here.Is(State::Connected));
}

TEST(a_machine_that_comes_back_takes_the_place_of_its_old_connection)
{
    Computer here;
    here.Use(k720);
    Client old(kLoopback, kPort); // Its network broke: it is still open here.
    LetIn(old);
    old.Send(Frames("720p.bin"));
    CHECK(WaitFor([&] { return here.Luma(k720) == 138; }));
    Client again(kLoopback, kPort);
    LetIn(again);
    CHECK_EQ(Closed(old), 5);
    CHECK_EQ(here.Luma(k720), -1);
    again.Send(Frames("720p.bin"));
    CHECK(WaitFor([&] { return here.Luma(k720) == 138; }));
    CHECK(here.Is(State::Connected));
}

// The picture

TEST(the_camera_and_the_picture_go_through)
{
    Computer here;
    Client c(kLoopback, kPort);
    c.Send(HelloMessage());
    EXPECT(c, Welcome);
    Message camera = Get(c);
    CHECK(camera.type == MessageType::Camera && !camera.flag && camera.size == k720);

    here.Use(k720);
    camera = Get(c);
    CHECK(camera.type == MessageType::Camera && camera.flag && camera.size == k720);
    CHECK_EQ(here.Luma(k720), -1);
    c.Send(Frames("720p.bin"));
    CHECK(WaitFor([&] { return here.Luma(k720) == 138; }));
    CHECK(WaitFor([&] { return here.receiver->Status().inUse; }));

    here.Use({ 640, 360 }); // Not a size of the protocol, so it is never asked for.
    here.Use(k1080);
    camera = Get(c);
    CHECK(camera.type == MessageType::Camera && camera.flag && camera.size == k1080);
    CHECK_EQ(here.Luma(k720), -1);

    here.receiver->SetCamera({ k1080, false });
    camera = Get(c);
    CHECK(camera.type == MessageType::Camera && !camera.flag);
}

TEST(frames_of_before_a_change_are_dropped)
{
    Computer here;
    here.Use(k1080);
    Client c(kLoopback, kPort);
    LetIn(c);
    c.Send(Frames("720p.bin")); // Good, but not in the wanted size.
    Pause(300);
    CHECK(here.Luma(k720) == -1 && here.Luma(k1080) == -1);
    CHECK(!c.Ended());
}

TEST(the_drawing_is_shown_live_and_ends_black_with_a_reason)
{
    Computer here;
    here.Use(k720);
    std::atomic<bool> stop = false;
    int result = -2;
    std::thread sender([&] { result = SendDrawing(kLoopback, kPort, stop, [](const std::string&) {}); });
    const bool shown = WaitFor([&] { return here.Luma(k720) > 0; });
    double best = 0;
    check::OneOfThree([&] {
        const int first = here.Pictures();
        const auto start = Milliseconds();
        Pause(2000);
        const double rate = (here.Pictures() - first) * 1000.0 / double(Milliseconds() - start);
        std::printf("      %.1f pictures a second\n", rate);
        best = std::max(best, rate);
        return rate >= 29 && rate <= 31;
    });
    here.Use(k1080);
    const bool larger = WaitFor([&] { return here.Luma(k1080) > 0; });
    stop = true;
    sender.join();
    CHECK(shown);
    CHECK(best >= 29 && best <= 31);
    CHECK(larger);
    CHECK_EQ(result, 0);
    CHECK(WaitFor([&] { return here.Is(State::Waiting); }));
    CHECK_EQ(here.Luma(k1080), -1);
    CHECK_EQ(here.Reason(), std::string("mac stopped sending."));
}

TEST(a_picture_that_cannot_be_decoded_asks_for_a_key_frame_and_then_ends)
{
    Computer here;
    here.Use(k720);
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
    // Each one waits for its KEY, which comes at most once a second.
    for (uint64_t time = 1; time < 200 && result < 0 && !c.Ended(); ++time) {
        c.Send(FrameMessage(time, k720, true, data));
        const int before = asked;
        for (const auto end = Milliseconds() + 1500; Milliseconds() < end && asked == before && result < 0 && !c.Ended();)
            if (const auto m = c.Next(10)) {
                asked += m->type == MessageType::Key;
                if (m->type == MessageType::Close) result = m->reason;
            }
    }
    CHECK(asked >= 1);
    CHECK_EQ(result, 8);
    CHECK(WaitFor([&] { return here.Reason() == "The picture of mac could not be decoded."; }));
    CHECK_EQ(here.Luma(k720), -1);
}

TEST(a_lost_connection_is_black_with_a_reason)
{
    for (const bool reset : { false, true }) {
        Computer here;
        here.Use(k720);
        Client c(kLoopback, kPort);
        LetIn(c);
        c.Send(Frames("720p.bin"));
        CHECK(WaitFor([&] { return here.Luma(k720) == 138; }));
        reset ? c.Reset() : c.Close();
        CHECK(WaitFor([&] { return here.Is(State::Waiting); }));
        CHECK_EQ(here.Luma(k720), -1);
        CHECK_EQ(here.Reason(), std::string("The connection to mac was lost."));
    }
}

TEST(a_stranger_does_not_hide_why_the_picture_ended)
{
    Computer here;
    {
        Client c(kLoopback, kPort);
        LetIn(c);
    }
    CHECK(WaitFor([&] { return here.Is(State::Waiting); }));
    here.tailnet.Change([](Tailnet& t) { t.user = "8"; });
    Client stranger(kLoopback, kPort);
    CHECK_EQ(Closed(stranger), 0);
    CHECK_EQ(here.Reason(), std::string("The connection to mac was lost."));
}

TEST(every_reason_of_the_sender_is_said)
{
    const std::pair<uint16_t, const char*> reasons[] = {
        { 1, "mac stopped sending." }, { 2, "mac has another version of DeskCam." }, { 6, "mac did not understand this computer." },
        { 7, "mac heard nothing from this computer for too long." }, { 8, "mac could not encode its picture." },
        { 9, "mac went to sleep." }, { 77, "mac ended the connection (reason 77)." },
    };
    Computer here;
    for (const auto& [reason, words] : reasons) {
        Client c(kLoopback, kPort);
        LetIn(c);
        c.Send(CloseMessage(CloseReason(reason)));
        if (!WaitFor([&] { return here.Is(State::Waiting) && here.Reason() == words; })) check::Fail(__FILE__, __LINE__, here.Reason());
    }
}

// Time

TEST(silence_on_either_side)
{
    constexpr int64_t kLimit = 1500;
    Computer here(true, [](ReceiverOptions& o) { o.ping = 100; o.silence = kLimit; });
    Client c(kLoopback, kPort);
    LetIn(c);
    // The receiver looks at the clock 4 times a second, and here whenever something comes. It pings while it has
    // nothing else to say, and a sender that speaks stays connected for longer than the limit.
    int pings = 0;
    for (const auto end = Milliseconds() + kLimit * 4 / 3; Milliseconds() < end;) {
        if (const auto m = c.Next(20)) pings += m->type == MessageType::Ping;
        CHECK(!c.Ended());
        c.Send(PingMessage());
    }
    CHECK(pings >= 5);
    CHECK(here.Is(State::Connected));
    const auto silent = Milliseconds();
    CHECK_EQ(Closed(c), 7);
    CHECK(Milliseconds() - silent >= kLimit - 100); // Not before its time.
    CHECK(WaitFor([&] { return here.Reason() == "mac was silent for too long."; }));
}

TEST(no_hello_in_time_is_closed_without_a_byte)
{
    Computer here(true, [](ReceiverOptions& o) { o.hello = 300; });
    Client c(kLoopback, kPort);
    CHECK_EQ(Closed(c), 0);
    CHECK(WaitFor([&] { return here.Reason() == "mac connected but said nothing."; }));
}

TEST(sleep_and_the_switch_tell_the_sender)
{
    Computer here;
    here.Use(k720);
    {
        Client c(kLoopback, kPort);
        LetIn(c);
        c.Send(Frames("720p.bin"));
        CHECK(WaitFor([&] { return here.Luma(k720) == 138; }));
        here.receiver->Sleep();
        CHECK_EQ(here.Luma(k720), -1);
        CHECK_EQ(Closed(c, 100), 9); // It is on its way when Sleep returns.
        here.receiver->Wake();
    }
    CHECK(WaitFor([&] { return here.Is(State::Waiting); }));
    CHECK_EQ(here.Reason(), std::string("This computer went to sleep."));
    Client c(kLoopback, kPort);
    LetIn(c);
    std::thread off([&] { here.receiver = nullptr; });
    const int reason = Closed(c);
    c.Close();
    off.join();
    CHECK_EQ(reason, 1);
}

TEST(after_waking_the_identity_is_checked_at_once)
{
    Computer here;
    Client c(kLoopback, kPort);
    LetIn(c);
    here.tailnet.Change([](Tailnet& t) { t.user = "8"; });
    here.receiver->Wake();
    CHECK_EQ(Closed(c, 2000), 0); // Not after the 5 seconds of the usual next check.
}

// The menu

TEST(the_menu_says_direct_or_relayed_and_whether_somebody_looks)
{
    Computer here(true, [](ReceiverOptions& o) { o.firstRecheck = o.recheck = 100; });
    CHECK_EQ(here.Line(), std::string("Waiting for one of your machines"));
    Client c(kLoopback, kPort);
    LetIn(c);
    CHECK(WaitFor([&] { return here.Line() == "Connected to mac (direct)"; }));
    CHECK_EQ(StatusLines(here.receiver->Status()).value(1).toStdString(), std::string("No app uses the camera, and the window is not shown"));
    here.Use(k720);
    CHECK(WaitFor([&] { return here.Line() == "Receiving from mac (direct)"; }));
    here.tailnet.Change([](Tailnet& t) { t.curAddr = ""; });
    CHECK(WaitFor([&] { return here.Line() == "Receiving from mac (relayed, slower)"; }));
}

TEST(a_name_from_elsewhere_fits_in_one_line)
{
    CHECK_EQ(ShownName("mac\r\n\tx").toStdString(), std::string("macx"));
    CHECK_EQ(ShownName("a\xE2\x80\xAE" "b").toStdString(), std::string("ab")); // Right-to-left override.
    CHECK_EQ(ShownName("").toStdString(), std::string("A machine without a name"));
    CHECK_EQ(ShownName(std::string(500, 'x')).size(), 40);
    std::string faces;
    for (int i = 0; i < 50; ++i) faces += "\xF0\x9F\x98\x80";
    CHECK_EQ(ShownName(faces).toUcs4().size(), 40); // None of them cut in half.
}

// Bad input

TEST(every_bad_sample_is_refused_and_the_receiver_stays)
{
    Computer here;
    here.Use(k720);
    int count = 0;
    for (const auto& entry : fs::directory_iterator(kSamples / "to-receiver/bad")) {
        if (entry.path().extension() != ".bin") continue;
        const Bytes sample = Sample(entry.path());
        auto text = entry.path();
        std::ifstream lines(text.replace_extension(".txt"));
        std::string first, want;
        for (std::string line; std::getline(lines, line);) {
            if (first.empty()) first = line;
            want = line;
        }
        const bool greeted = first.starts_with("hello");
        const std::string error = want.substr(want.find(' ') + 1);

        CHECK(WaitFor([&] { return here.Is(State::Waiting); }));
        Client c(kLoopback, kPort);
        CHECK(c.Connected());
        const auto hello = ptrdiff_t(greeted ? 16 : sample.size());
        c.Send({ sample.begin(), sample.begin() + hello });
        if (greeted) {
            EXPECT(c, Welcome);
            EXPECT(c, Camera);
            c.Send({ sample.begin() + hello, sample.end() });
        }
        if (error == "cut-short") c.Finish();
        const int reason = Closed(c);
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
    CHECK(WaitFor([&] { return here.Luma(k720) == 138; }));
}

int main(int argc, char** argv)
{
    QCoreApplication qt(argc, argv);
    return check::RunAll(argc > 1 ? argv[1] : "");
}
