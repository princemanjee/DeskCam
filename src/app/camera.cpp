#include "app/camera.h"

#include <thread>

namespace deskcam {

namespace {
constexpr DWORD kLookMs = 50; // How often the thread looks whether the camera is still needed.
}

std::vector<std::wstring> CameraLabels(const std::vector<std::wstring>& names)
{
    std::map<std::wstring, int> seen;
    std::vector<std::wstring> labels;
    for (const auto& name : names) {
        const int count = ++seen[name];
        labels.push_back(L"Camera: " + name + (count > 1 ? L" (" + std::to_wstring(count) + L")" : L""));
    }
    return labels;
}

Camera::State Camera::Now() const
{
    std::lock_guard hold(lock_);
    return state_;
}

std::wstring Camera::Problem() const
{
    switch (Now()) {
    case State::NoPicture: return name_ + L" gives no picture. Another app may be using it.";
    case State::Refused:
        return L"Windows does not let DeskCam use the camera. Turn on Settings > Privacy & security > Camera > "
               L"Let desktop apps access your camera.";
    default: return {};
    }
}

bool Camera::Running() const
{
    std::lock_guard hold(lock_);
    return running_;
}

void Camera::Hurry()
{
    {
        std::lock_guard hold(lock_);
        hurry_ = true;
    }
    wake_.notify_all();
}

void Camera::TakenAway()
{
    if (gone_.exchange(true)) return;
    {
        std::lock_guard hold(lock_);
        picture_ = nullptr;
        ++version_;
    }
    wake_.notify_all();
    if (rules_.changed) rules_.changed();
}

void Camera::SetState(State state)
{
    {
        std::lock_guard hold(lock_);
        if (state_ == state) return;
        state_ = state;
    }
    if (rules_.changed) rules_.changed();
}

void Camera::SetUse(const CameraUser* use, Size frame)
{
    std::lock_guard hold(lock_);
    uses_[use] = frame;
    if (running_ || gone_) return;
    running_ = opening_ = true;
    state_ = State::Starting;
    pictureAt_ = GetTickCount64();
    // Nobody waits for this thread, because a device can hang while it opens or closes.
    std::thread([self = shared_from_this()] { self->Run(); }).detach();
}

void Camera::EndUse(const CameraUser* use)
{
    {
        std::lock_guard hold(lock_);
        frame_ = Frame();
        uses_.erase(use);
        lastUsedAt_ = GetTickCount64();
    }
    wake_.notify_all();
}

bool Camera::Needed() const
{
    if (gone_) return false;
    return !uses_.empty() || (!hurry_ && GetTickCount64() < lastUsedAt_ + rules_.lingerMs);
}

Size Camera::Frame() const
{
    Size largest;
    for (const auto& [use, size] : uses_)
        if (size.height > largest.height) largest = size;
    return uses_.empty() ? frame_ : largest;
}

void Camera::Run()
{
    winrt::init_apartment();
    do {
        try {
            Show();
        } catch (...) {
            Fail(winrt::to_hresult());
        }
    } while (!Finished());
    winrt::uninit_apartment();
}

// Opens the camera and takes its pictures until nobody needs them, or another format is better.
void Camera::Show()
{
    Size frame;
    {
        std::lock_guard hold(lock_);
        frame = Frame();
        opening_ = true;
        pictureAt_ = GetTickCount64();
    }
    const auto device = rules_.open(link_, frame);
    uint64_t last = GetTickCount64();
    {
        std::lock_guard hold(lock_);
        opening_ = false;
        pictureAt_ = last;
    }
    std::shared_ptr<CameraPicture> next;
    for (;;) {
        {
            std::lock_guard hold(lock_);
            if (!Needed()) { // Never show an old picture when it is used again.
                picture_ = nullptr;
                ++version_;
                return;
            }
            frame = Frame();
        }
        if (!device->Suits(frame)) return;
        if (!next || next.use_count() > 1) next = std::make_shared<CameraPicture>(); // Somebody still draws it.
        if (device->Read(*next, kLookMs)) {
            last = GetTickCount64();
            {
                std::lock_guard hold(lock_);
                if (gone_) continue;
                pictureAt_ = last;
                picture_.swap(next);
                ++version_;
            }
            SetState(State::Live);
        } else if (GetTickCount64() - last >= rules_.silentMs) {
            winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        }
    }
}

// Black, and why; then a pause before the next attempt.
void Camera::Fail(HRESULT why)
{
    const uint64_t failedAt = GetTickCount64();
    wchar_t text[80];
    swprintf_s(text, L"DeskCam: the camera failed with 0x%08X\n", unsigned(why));
    OutputDebugStringW(text);

    std::unique_lock hold(lock_);
    picture_ = nullptr;
    ++version_;
    const bool isNew = state_ == State::Starting || state_ == State::Live;
    const auto pause = [&](DWORD ms) {
        const uint64_t now = GetTickCount64(), until = failedAt + ms;
        if (now < until) wake_.wait_for(hold, std::chrono::milliseconds(until - now), [&] { return !Needed(); });
    };
    if (isNew) pause(rules_.settleMs);
    if (!Needed()) return;
    hold.unlock();
    if (rules_.isThere && !rules_.isThere(link_)) return TakenAway();
    SetState(why == E_ACCESSDENIED ? State::Refused : State::NoPicture);
    hold.lock();
    pause(rules_.retryMs);
}

bool Camera::Finished()
{
    {
        std::lock_guard hold(lock_);
        if (Needed()) return false;
        running_ = false;
        state_ = State::Off;
        picture_ = nullptr;
        ++version_;
    }
    if (rules_.changed) rules_.changed();
    return true;
}

// Opening or reading can hang in the driver. Then its thread cannot say so.
void Camera::NoticeSilence()
{
    {
        std::lock_guard hold(lock_);
        const bool waits = running_ && (state_ == State::Starting || state_ == State::Live);
        if (!waits || GetTickCount64() - pictureAt_ < (opening_ ? rules_.openMs : rules_.silentMs)) return;
        picture_ = nullptr;
        ++version_;
    }
    SetState(State::NoPicture);
}

bool CameraUser::Next(std::shared_ptr<const CameraPicture>& picture)
{
    camera_->NoticeSilence();
    std::lock_guard hold(camera_->lock_);
    if (camera_->version_ == seen_) return false;
    seen_ = camera_->version_;
    picture = camera_->picture_;
    return true;
}

}
