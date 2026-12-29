#pragma once

#include "core/result.hpp"

#include <chrono>
#include <cstdint>

namespace aim::app {

class FramePacer final : public NonCopyable {
public:
    using Clock = std::chrono::steady_clock;

    FramePacer() noexcept;
    ~FramePacer() noexcept;

    void reset() noexcept;
    void pace(Clock::time_point frame_start, std::uint32_t max_fps) noexcept;

private:
    void sleep_short(std::chrono::nanoseconds duration) const noexcept;

    Clock::time_point next_deadline_{};
    std::uint32_t last_max_fps_ = 0;

#ifdef _WIN32
    void* waitable_timer_ = nullptr;
    bool timer_period_active_ = false;
#endif
};

} // namespace aim::app
