// The app's sender against connections on 127.0.0.1, with a stand-in for Tailscale. Needs no setup and
// shows nothing on screen.
#include "sender.h"

#include "app/feed.h"
#include "app/h264_decoder.h"
#include "app/h264_encoder.h"
#include "check.h"

#include <chrono>
#include <cstdlib>
#include <functional>
#include <thread>

using namespace deskcam;
using namespace deskcam::testing;

namespace {
constexpr Size k720{ 1280, 720 };
constexpr Size k1080{ 1920, 1080 };

bool WaitFor(const std::function<bool()>& ready, DWORD ms = 5000)
{
    for (const auto end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(5))
        if (ready()) return true;
    return ready();
}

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
}

// Encoder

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
        const auto bits = [&](int seconds) {
            size_t bytes = 0;
            for (int i = 0; i < seconds * 30; ++i, ++frame) {
                bool key = frame == 0;
                bytes += encoder.Encode(pages[frame / 15 % pages.size()],frame * 33'333, key).size();
                CHECK_EQ(key, frame == 0);
            }
            return double(bytes) * 8 / seconds;
        };
        bits(1);
        const double fast = bits(2);
        encoder.SetBitRate(1'500'000);
        bits(1);
        const double slow = bits(2);
        std::printf("      %s: %.1f Mbit/s of 6, then %.1f of 1.5\n", winrt::to_string(encoder.Name()).c_str(), fast / 1e6, slow / 1e6);
        CHECK(fast < 9'000'000);
        CHECK(slow < 3'500'000 && slow < fast);
    }
}

int main(int count, char** words)
{
    winrt::init_apartment();
    winrt::check_hresult(MFStartup(MF_VERSION));
    const int result = check::RunAll(count > 1 ? words[1] : "");
    MFShutdown();
    return result;
}
