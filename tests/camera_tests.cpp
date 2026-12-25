// When a camera goes on and off, and what DeskCam says when it gives no picture. The camera is a made-up one,
// so this opens no device and needs no setup.
#include "app/camera.h"
#include "check.h"

#include <functional>

using namespace deskcam;

namespace {
constexpr Size k720{ 1280, 720 }, k1080{ 1920, 1080 };

bool WaitFor(const std::function<bool()>& ready, DWORD ms = 3000)
{
    for (const auto end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(5))
        if (ready()) return true;
    return ready();
}

// What the made-up device does, and what was done to it.
struct Device {
    std::atomic<HRESULT> openFails = S_OK, readFails = S_OK;
    std::atomic<bool> hangs = false;    // While opening.
    std::atomic<bool> silent = false;
    std::atomic<bool> there = true;
    std::atomic<bool> oneFormat = false; // The same is the best for every frame size.
    std::atomic<int> opened = 0, open = 0, most = 0, changes = 0;
    std::atomic<uint32_t> height = 0;   // Of the frame it was opened for.
    std::atomic<uint8_t> grey = 1;      // Of its pictures.
};

class MadeUp : public OpenedCamera {
public:
    MadeUp(Device& d, Size frame) : d_(d), frame_(frame)
    {
        ++d_.opened;
        while (d_.hangs) Sleep(5);
        winrt::check_hresult(d_.openFails.load());
        d_.height = frame.height;
        d_.most = std::max<int>(d_.most, ++d_.open);
    }
    ~MadeUp() override { --d_.open; }
    bool Suits(Size frame) const override { return d_.oneFormat || frame == frame_; }
    bool Read(CameraPicture& into, DWORD ms) override
    {
        winrt::check_hresult(d_.readFails.load());
        if (d_.silent) {
            Sleep(ms);
            return false;
        }
        Sleep(5);
        into.size = { 2, 2 };
        into.bgra.assign(16, d_.grey);
        return true;
    }

private:
    Device& d_;
    const Size frame_;
};

struct Test {
    Device& device = *new Device; // Never deleted: the last call of the camera's thread may come after the test.
    std::shared_ptr<Camera> camera;
    Test()
    {
        CameraRules rules;
        rules.open = [&device = device](const std::wstring&, Size frame) { return std::make_unique<MadeUp>(device, frame); };
        rules.isThere = [&device = device](const std::wstring&) { return device.there.load(); };
        rules.changed = [&device = device] { ++device.changes; };
        rules.silentMs = 400;
        rules.openMs = 800;
        rules.retryMs = 200;
        rules.lingerMs = 150;
        rules.settleMs = 50;
        camera = std::make_shared<Camera>(L"link", L"Desk camera", rules);
    }
    ~Test()
    {
        device.hangs = false;
        camera->Hurry();
        WaitFor([&] { return !camera->Running(); });
    }
    bool Closed() { return WaitFor([&] { return !camera->Running(); }) && device.open == 0; }
};

// The grey of the newest picture; 0 is black.
struct Eye {
    CameraUser use;
    std::shared_ptr<const CameraPicture> picture;
    Eye(Test& t, Size frame = k720) : use(t.camera, frame) {}
    int Grey()
    {
        use.Next(picture);
        return picture ? picture->bgra.at(0) : 0;
    }
};
using State = Camera::State;
}

TEST(cameras_of_the_same_name_get_a_number)
{
    const std::vector<std::wstring> want{ L"Camera: A", L"Camera: B", L"Camera: A (2)", L"Camera: A (3)" };
    CHECK(CameraLabels({ L"A", L"B", L"A", L"A" }) == want);
}

TEST(a_camera_is_open_only_while_it_is_used)
{
    Test t;
    Sleep(50);
    CHECK_EQ(t.device.opened.load(), 0);
    CHECK(t.camera->Now() == State::Off);
    {
        Eye eye(t);
        CHECK(WaitFor([&] { return eye.Grey() == 1; }));
        CHECK(t.camera->Now() == State::Live);
        CHECK_EQ(t.device.open.load(), 1);
    }
    CHECK(t.Closed());
    CHECK(t.camera->Now() == State::Off);
}

TEST(two_uses_share_one_open_camera)
{
    Test t;
    auto preview = std::make_unique<Eye>(t), running = std::make_unique<Eye>(t);
    CHECK(WaitFor([&] { return preview->Grey() == 1 && running->Grey() == 1; }));
    preview = nullptr;
    Sleep(300);
    t.device.grey = 2;
    CHECK(WaitFor([&] { return running->Grey() == 2; }));
    running = nullptr;
    Sleep(20);
    running = std::make_unique<Eye>(t); // Handed over: it does not go off in between.
    CHECK(WaitFor([&] { return running->Grey() == 2; }));
    CHECK_EQ(t.device.opened.load(), 1);
}

TEST(an_old_picture_is_never_shown_when_it_is_used_again)
{
    Test t;
    {
        Eye eye(t);
        CHECK(WaitFor([&] { return eye.Grey() == 1; }));
    }
    CHECK(t.Closed());
    t.device.hangs = true;
    t.device.grey = 2;
    Eye eye(t);
    Sleep(50);
    CHECK_EQ(eye.Grey(), 0);
    t.device.hangs = false;
    CHECK(WaitFor([&] { return eye.Grey() == 2; }));
}

TEST(another_frame_size_opens_it_again_only_for_another_format)
{
    Test t;
    Eye eye(t);
    CHECK(WaitFor([&] { return eye.Grey() == 1; }));
    eye.use.For(k1080);
    CHECK(WaitFor([&] { return t.device.height == 1080u; }));
    CHECK_EQ(t.device.opened.load(), 2);
    CHECK_EQ(t.device.most.load(), 1); // Never both at once.
    {
        Eye lesser(t, k720); // The larger one counts.
        Sleep(100);
        CHECK_EQ(t.device.opened.load(), 2);
    }
    t.device.oneFormat = true;
    eye.use.For(k720);
    Sleep(150);
    CHECK_EQ(t.device.opened.load(), 2);
}

TEST(a_camera_that_does_not_open_is_tried_again)
{
    Test t;
    t.device.openFails = HRESULT_FROM_WIN32(ERROR_BUSY);
    Eye eye(t);
    CHECK(WaitFor([&] { return t.camera->Now() == State::NoPicture; }));
    CHECK(t.camera->Problem() == L"Desk camera gives no picture. Another app may be using it.");
    CHECK(WaitFor([&] { return t.device.opened >= 3; }));
    CHECK(t.camera->Now() == State::NoPicture); // The message stays between the attempts.
    CHECK_EQ(t.device.changes.load(), 1);
    CHECK_EQ(eye.Grey(), 0);
    t.device.openFails = S_OK;
    CHECK(WaitFor([&] { return eye.Grey() == 1; }));
    CHECK(WaitFor([&] { return t.camera->Problem().empty(); }));
}

TEST(a_camera_that_windows_refuses_says_which_setting)
{
    Test t;
    t.device.openFails = E_ACCESSDENIED;
    Eye eye(t);
    CHECK(WaitFor([&] { return t.camera->Now() == State::Refused; }));
    CHECK(t.camera->Problem() == L"Windows does not let DeskCam use the camera. Turn on Settings > Privacy & security > Camera > Let desktop apps access your camera.");
    t.device.openFails = S_OK;
    CHECK(WaitFor([&] { return eye.Grey() == 1; }));
}

TEST(a_camera_that_falls_silent_has_failed)
{
    Test t;
    Eye eye(t);
    CHECK(WaitFor([&] { return eye.Grey() == 1; }));
    t.device.silent = true;
    CHECK(WaitFor([&] { return eye.Grey() == 0; }));
    CHECK(WaitFor([&] { return t.camera->Now() == State::NoPicture; }));
    t.device.silent = false;
    CHECK(WaitFor([&] { return eye.Grey() == 1; }));
}

TEST(a_camera_that_hangs_while_it_opens_has_failed_and_blocks_nobody)
{
    Test t;
    t.device.hangs = true;
    const auto begin = GetTickCount64();
    Eye eye(t);
    CHECK(WaitFor([&] {
        eye.Grey();
        return t.camera->Now() == State::NoPicture;
    }));
    CHECK(GetTickCount64() - begin >= 780); // Not after the 400 ms for a picture: a slow camera is not a broken one.
    {
        const auto start = GetTickCount64();
        Eye other(t);
        CHECK(GetTickCount64() - start < 50);
    }
    t.device.hangs = false;
    CHECK(WaitFor([&] { return eye.Grey() == 1; }));
}

TEST(nobody_needs_it_so_it_is_not_tried_again)
{
    Test t;
    t.device.openFails = E_FAIL;
    {
        Eye eye(t);
        CHECK(WaitFor([&] { return t.device.changes == 1; }));
    }
    CHECK(t.Closed());
    CHECK(t.camera->Problem().empty());
    CHECK(WaitFor([&] { return t.device.changes == 2; })); // So that the menu's words go too.
    const int before = t.device.opened;
    Sleep(400);
    CHECK_EQ(t.device.opened.load(), before);
}

TEST(an_unplugged_camera_is_gone_for_good)
{
    Test t;
    Eye eye(t);
    CHECK(WaitFor([&] { return eye.Grey() == 1; }));
    t.device.there = false;
    t.device.readFails = E_FAIL;
    CHECK(WaitFor([&] { return t.camera->Gone(); }));
    CHECK(WaitFor([&] { return !t.camera->Running(); }));
    CHECK(t.camera->Problem().empty()); // It is not a camera that gives no picture.
    CHECK_EQ(eye.Grey(), 0);
    const int before = t.device.opened;
    t.device.there = true;
    t.device.readFails = S_OK;
    Eye again(t);
    Sleep(300);
    CHECK_EQ(again.Grey(), 0);
    CHECK_EQ(t.device.opened.load(), before);
}

TEST(windows_can_say_first_that_it_is_unplugged)
{
    Test t;
    Eye eye(t);
    CHECK(WaitFor([&] { return eye.Grey() == 1; }));
    t.camera->TakenAway();
    CHECK_EQ(eye.Grey(), 0);
    CHECK(t.Closed());
    CHECK_EQ(eye.Grey(), 0);
}

int main(int count, char** words) { return check::RunAll(count > 1 ? words[1] : ""); }
