#pragma once

#include "core/i_platform.hpp"

#include <cstdint>

namespace aim::platform {

[[nodiscard]] Key map_sdl_keycode(std::uint32_t sdl_keycode) noexcept;
[[nodiscard]] Key map_sdl_scancode(std::uint32_t sdl_scancode) noexcept;
[[nodiscard]] MouseButton map_sdl_mouse_button(std::uint8_t sdl_button) noexcept;

class InputStateTracker {
public:
    void reset() noexcept;
    void begin_frame() noexcept;

    void on_key(Key key, bool down) noexcept;
    void on_mouse_button(MouseButton button, bool down) noexcept;
    void on_mouse_motion(float dx, float dy, std::uint64_t timestamp_ns);
    void on_mouse_wheel(float scroll_y) noexcept;
    void on_focus_lost() noexcept;

    [[nodiscard]] const InputSnapshot& snapshot() const noexcept { return state_; }

private:
    InputSnapshot state_;
};

} // namespace aim::platform
