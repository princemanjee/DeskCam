// When the next picture is due: 30 a second, without drifting.
#pragma once
#include <chrono>

namespace deskcam {

class FrameClock {
public:
    using Time = std::chrono::steady_clock::time_point;

    explicit FrameClock(Time start) : start_(start) {}

    // Pictures that were missed are left out, not made up for in a rush.
    Time Next(Time now)
    {
        const auto passed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - start_).count();
        const long long due = passed * 30 / 1'000'000'000 + 1;
        count_ = due > count_ ? due : count_ + 1;
        return start_ + std::chrono::nanoseconds((count_ * 1'000'000'000 + 29) / 30);
    }

private:
    Time start_;
    long long count_ = 0;
};

}
