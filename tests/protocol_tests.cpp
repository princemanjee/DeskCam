// The app's reader and identity check against every file in tests/protocol/samples.
#include "check.h"
#include "core/feed_protocol.h"
#include "core/identity.h"
#include "core/json.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>

namespace fs = std::filesystem;
using namespace deskcam;
using Side = FeedReader::Side;

namespace {
const fs::path kSamples = DESKCAM_SAMPLES;

std::string Load(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    CHECK(in);
    return { std::istreambuf_iterator<char>(in), {} };
}
Bytes LoadBytes(const fs::path& file)
{
    const std::string text = Load(file);
    return { text.begin(), text.end() };
}

std::string Line(const Message& m)
{
    std::ostringstream s;
    const auto size = [&] { s << " size=" << m.size.width << "x" << m.size.height; };
    switch (m.type) {
    case MessageType::Hello: s << "hello version=" << m.version; break;
    case MessageType::Wait: s << "wait"; break;
    case MessageType::Welcome: s << "welcome version=" << m.version; break;
    case MessageType::Camera: s << "camera"; size(); s << " in-use=" << m.flag; break;
    case MessageType::Frame: s << "frame time=" << m.time; size(); s << " key=" << m.flag << " data=" << m.data.size(); break;
    case MessageType::Key: s << "key"; break;
    case MessageType::Ping: s << "ping"; break;
    case MessageType::Close: s << "close reason=" << m.reason << " version=" << m.version; break;
    default: s << "?"; break;
    }
    return s.str() + "\n";
}

// The text of the .txt files. `step` is how many bytes come out of the network at once.
std::string ReadAll(Side side, std::span<const uint8_t> bytes, size_t step)
{
    FeedReader reader(side);
    reader.AllowFrames();
    std::string out;
    try {
        for (size_t at = 0; at < bytes.size(); at += step) {
            reader.Append(bytes.subspan(at, std::min(step, bytes.size() - at)));
            while (const auto m = reader.Next()) {
                out += Line(*m);
                if (m->type == MessageType::Close) return out;
            }
        }
        reader.End();
    } catch (const ProtocolError& e) {
        return out + "error " + e.what() + "\n";
    }
    return out + "end\n";
}

int EachSample(const char* folder, const char* extension, const std::function<void(const fs::path&, const std::string&)>& use)
{
    int count = 0;
    for (const char* quality : { "good", "bad" })
        for (const auto& entry : fs::directory_iterator(kSamples / folder / quality)) {
            if (entry.path().extension() != extension) continue;
            auto text = entry.path();
            use(entry.path(), Load(text.replace_extension(".txt")));
            ++count;
        }
    return count;
}

void Same(const std::string& got, const std::string& want, const fs::path& file)
{
    if (got != want) check::Fail(__FILE__, __LINE__, file.filename().string() + "\n--- got\n" + got + "--- want\n" + want);
}

std::string ErrorOf(FeedReader& reader)
{
    try {
        while (reader.Next()) {}
    } catch (const ProtocolError& e) {
        return e.what();
    }
    return "none";
}
}

TEST(every_sample_for_a_receiver_reads_as_written_down)
{
    for (const size_t step : { size_t(1) << 20, size_t(1000), size_t(7) })
        CHECK(EachSample("to-receiver", ".bin", [&](const fs::path& file, const std::string& want) {
            Same(ReadAll(Side::Receiver, LoadBytes(file), step), want, file);
        }) > 20);
}

TEST(every_sample_for_a_sender_reads_as_written_down)
{
    for (const size_t step : { size_t(1) << 20, size_t(1) })
        CHECK(EachSample("to-sender", ".bin", [&](const fs::path& file, const std::string& want) {
            Same(ReadAll(Side::Sender, LoadBytes(file), step), want, file);
        }) > 5);
}

TEST(every_identity_sample_is_judged_as_written_down)
{
    CHECK(EachSample("identity", ".json", [&](const fs::path& file, const std::string& want) {
        const auto sample = Json::Parse(Load(file));
        CHECK(sample);
        const std::string remote = (*sample)["remote"].text;
        const Identity i = Identify(remote.substr(0, remote.rfind(':')), (*sample)["status"], (*sample)["whois"]);
        Same(i ? "allow id=" + i.id + " name=" + i.name + "\n" : "refuse " + i.refusal + "\n", want, file);
    }) > 10);
}

TEST(a_frame_before_the_camera_was_asked_for_is_a_wrong_message)
{
    FeedReader reader(Side::Receiver);
    reader.Append(LoadBytes(kSamples / "to-receiver/good/720p.bin"));
    CHECK_EQ(ErrorOf(reader), "wrong-message");
}

TEST(a_wrong_length_is_refused_before_the_body_comes)
{
    FeedReader reader(Side::Receiver);
    reader.AllowFrames();
    reader.Append(HelloMessage());
    reader.Append(Bytes{ 5, 0, 0, 0, 1, 0, 0x20, 0 }); // 2 MiB and one byte.
    CHECK_EQ(ErrorOf(reader), "length");
}

TEST(written_messages_are_read_back)
{
    Bytes all = WaitMessage();
    for (const Bytes& m : { WelcomeMessage(), CameraMessage({ 1920, 1080 }, true), KeyMessage(), PingMessage(), CloseMessage(CloseReason::Sleep) })
        all.insert(all.end(), m.begin(), m.end());
    CHECK_EQ(ReadAll(Side::Sender, all, all.size()),
        "wait\nwelcome version=1\ncamera size=1920x1080 in-use=1\nkey\nping\nclose reason=9 version=1\n");
}

TEST(any_changed_byte_is_read_without_a_crash)
{
    // Whatever the bytes, the reader ends with a message or an error of its own.
    const Bytes good = LoadBytes(kSamples / "to-receiver/good/720p.bin");
    for (size_t at = 0; at < good.size(); ++at)
        for (const int change : { 0x01, 0x80, 0xFF }) {
            Bytes bad = good;
            bad[at] ^= uint8_t(change);
            CHECK(!ReadAll(Side::Receiver, bad, bad.size()).empty());
        }
}

TEST(json_keeps_long_numbers_and_refuses_what_is_not_json)
{
    const auto j = Json::Parse(R"( {"a": [9007199254740993, -1.5e3, true, null], "b\n\u00e9\ud83d\ude00": {"c": ""}} )");
    CHECK(j);
    CHECK_EQ((*j)["a"].items.at(0).text, "9007199254740993");
    CHECK_EQ((*j)["a"].items.size(), size_t(4));
    CHECK((*j)["b\n\xC3\xA9\xF0\x9F\x98\x80"]["c"].kind == Json::Kind::Text);
    CHECK((*j)["no"]["such"]["field"].kind == Json::Kind::Missing);
    for (const char* bad : { "", "{", "[1,]", "{\"a\":1,}", "01", "1.", "\"a", "\"\\ud800\"", "\"\\x\"", "nul", "{} {}", "{a:1}", "-", "\"\n\"" })
        if (Json::Parse(bad)) check::Fail(__FILE__, __LINE__, bad);
    CHECK(!Json::Parse(std::string(100000, '[')));
}

TEST(own_address_is_only_one_of_tailscales_range)
{
    const auto own = [](const char* state, const char* list) {
        return OwnAddress(*Json::Parse(std::string(R"({"BackendState":")") + state + R"(","Self":{"TailscaleIPs":)" + list + "}}"));
    };
    CHECK_EQ(own("Running", R"(["fd7a::1","100.64.0.1"])"), "100.64.0.1");
    CHECK_EQ(own("Running", R"(["100.127.255.255"])"), "100.127.255.255");
    for (const char* list : { R"(["127.0.0.1"])", R"(["0.0.0.0"])", R"(["100.128.0.1"])", R"(["100.63.0.1"])",
             R"(["192.168.1.1"])", R"(["100.64.0.1x"])", R"(["100.64.0.256"])",
             R"(["100.64.0"])", R"(["100.64.0."])", R"(["100.64.0.0001"])", R"(["100.64.0.1."])", R"([""])",
             R"([" 100.64.0.1"])", R"(["100.+64.0.1"])", "[]", "null", "7" })
        CHECK_EQ(own("Running", list), "");
    CHECK_EQ(own("Stopped", R"(["100.64.0.1"])"), "");
}

TEST(link_is_direct_relayed_or_unknown)
{
    const auto link = [](const char* peer) {
        return LinkTo("nA", *Json::Parse(std::string(R"({"Peer":{"k0":{"ID":"nB","CurAddr":"1.2.3.4:5"},"k1":{"ID":"nA",)") + peer + "}}}"));
    };
    CHECK(link(R"("CurAddr":"10.0.0.2:41641","Relay":"fra")") == Link::Direct);
    CHECK(link(R"("CurAddr":"","Relay":"fra")") == Link::Relayed);
    CHECK(link(R"("CurAddr":"","Relay":"","PeerRelay":"100.64.0.9:1")") == Link::Relayed);
    CHECK(link(R"("CurAddr":"","Relay":"")") == Link::Unknown);
    CHECK(LinkTo("nC", *Json::Parse(R"({"Peer":null})")) == Link::Unknown);
}

TEST(only_the_owners_own_computers_are_offered)
{
    // User ids that a double cannot tell apart.
    const auto peer = [](const std::string& id, const std::string& more) {
        return "\"k" + id + R"(":{"ID":")" + id + R"(","UserID":9007199254740993,"DNSName":")" + id
            + R"(.example.ts.net.","TailscaleIPs":["fd7a::1","100.64.0.9"],)" + more + "}";
    };
    const auto offered = [&](const std::string& self, const std::string& state) {
        return OwnMachines(*Json::Parse(R"({"BackendState":")" + state + R"(","Self":{"ID":"me","UserID":9007199254740993)" + self + R"(},"Peer":{)"
            + peer("pc", R"("OS":"windows","Online":true)") + "," + peer("mac", R"("OS":"macOS","Online":false,"Tags":[],"ShareeNode":false)") + ","
            + peer("phone", R"("OS":"iOS","Online":true)") + "," + peer("tagged", R"("OS":"windows","Tags":["tag:x"])") + ","
            + peer("shared", R"("OS":"windows","ShareeNode":true)") + "," + peer("me", R"("OS":"windows")") + ","
            + R"("o":{"ID":"other","UserID":9007199254740992,"OS":"windows","TailscaleIPs":["100.64.0.8"]},)"
            + peer("tux", R"("OS":"linux","Online":true)") + ","
            + R"("t":{"ID":"other-tux","UserID":9007199254740992,"OS":"linux","TailscaleIPs":["100.64.0.7"],"Online":true},)"
            + R"("l":{"ID":"lan","UserID":9007199254740993,"OS":"windows","TailscaleIPs":["192.168.1.2"]},"n":7}})"));
    };
    const Peers found = offered("", "Running");
    CHECK_EQ(found.refusal, "");
    CHECK_EQ(found.machines.size(), size_t(3));
    CHECK_EQ(found.machines[0].name, "mac");
    CHECK(!found.machines[0].online);
    CHECK_EQ(found.machines[1].id, "pc");
    CHECK_EQ(found.machines[1].address, "100.64.0.9");
    CHECK(found.machines[1].online);
    CHECK_EQ(found.machines[2].id, "tux"); // the owner's Linux machine, not the one of another user
    CHECK(found.machines[2].online);
    CHECK_EQ(offered("", "Stopped").refusal, "tailscale-off");
    CHECK_EQ(OwnMachines(Json{}).refusal, "tailscale-off");
    CHECK_EQ(offered(R"(,"Tags":["tag:x"])", "Running").refusal, "self-tagged");
}

int main() { return check::RunAll(); }
