#include "frame_pacer.hpp"

#include <algorithm>
#include <cmath>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// windows.h must precede timeapi.h on MinGW/Windows SDK headers.
// clang-format off
#include <windows.h>
#include <timeapi.h>
// clang-format on
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#define AIMTRAINER_HAS_X86_PAUSE 1
#endif

namespace aim::app {

FramePacer::FramePacer() noexcept {
#ifdef _WIN32
    timer_period_active_ = (timeBeginPeriod(1u) == TIMERR_NOERROR);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_ALL_ACCESS);
    if (timer == nullptr) {
        timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    waitable_timer_ = static_cast<void*>(timer);
#endif
}

FramePacer::~FramePacer() noexcept {
#ifdef _WIN32
    if (waitable_timer_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(waitable_timer_));
        waitable_timer_ = nullptr;
    }
    if (timer_period_active_) {
        timeEndPeriod(1u);
        timer_period_active_ = false;
    }
#endif
}

void FramePacer::reset() noexcept {
    next_deadline_ = Clock::time_point{};
    last_max_fps_ = 0;
}

void FramePacer::sleep_short(std::chrono::nanoseconds duration) const noexcept {
#ifdef _WIN32
    if (waitable_timer_ != nullptr) {
        LARGE_INTEGER due{};
        // Negative values express relative wait time in 100-nanosecond intervals.
        due.QuadPart = -std::max<LONGLONG>(1000ll, static_cast<LONGLONG>(duration.count() / 100ll));
        auto handle = static_cast<HANDLE>(waitable_timer_);
        if (SetWaitableTimer(handle, &due, 0, nullptr, nullptr, FALSE) != 0) {
            (void)WaitForSingleObject(handle, INFINITE);
            return;
        }
    }
#endif
    std::this_thread::sleep_for(duration);
}

void FramePacer::pace(Clock::time_point frame_start, std::uint32_t max_fps) noexcept {
    if (max_fps == 0u) {
        reset();
        return;
    }

    const std::uint32_t effective_fps = std::clamp(max_fps, 30u, 2000u);
    const auto target_period = std::chrono::nanoseconds(
        static_cast<std::int64_t>(std::llround(1.0e9 / static_cast<double>(effective_fps))));

    if (effective_fps != last_max_fps_ || next_deadline_ == Clock::time_point{}) {
        next_deadline_ = frame_start + target_period;
        last_max_fps_ = effective_fps;
    } else {
        next_deadline_ += target_period;
        if (next_deadline_ < frame_start) {
            // Avoid catch-up bursts after hitches, pauses, or alt-tab stalls.
            next_deadline_ = frame_start + target_period;
        }
    }

    if (Clock::now() >= next_deadline_) {
        next_deadline_ = Clock::now();
        return;
    }

    constexpr auto kSpinReserve = std::chrono::microseconds(2000);
    constexpr auto kMinSleepChunk = std::chrono::microseconds(500);
    constexpr auto kMaxSleepChunk = std::chrono::milliseconds(4);

    while (true) {
        const Clock::time_point now = Clock::now();
        if (now >= next_deadline_) {
            return;
        }
        const auto remaining = next_deadline_ - now;
        if (remaining <= kSpinReserve) {
            break;
        }
        const auto max_chunk = std::chrono::duration_cast<Clock::duration>(kMaxSleepChunk);
        const auto reserve = std::chrono::duration_cast<Clock::duration>(kSpinReserve);
        const auto sleep_budget = std::min(remaining - reserve, max_chunk);
        if (sleep_budget < std::chrono::duration_cast<Clock::duration>(kMinSleepChunk)) {
            break;
        }
        sleep_short(std::chrono::duration_cast<std::chrono::nanoseconds>(sleep_budget));
    }

    while (Clock::now() < next_deadline_) {
#ifdef AIMTRAINER_HAS_X86_PAUSE
        _mm_pause();
#else
        std::this_thread::yield();
#endif
    }
}

} // namespace aim::app
