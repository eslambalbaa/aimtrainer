#include "input_mapping.hpp"

#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <cmath>

namespace aim::platform {

Key map_sdl_keycode(std::uint32_t sdl_keycode) noexcept {
    switch (sdl_keycode) {
    case SDLK_ESCAPE:
        return Key::Escape;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        return Key::Return;
    case SDLK_SPACE:
        return Key::Space;
    case SDLK_TAB:
        return Key::Tab;
    case SDLK_BACKSPACE:
        return Key::Backspace;
    case SDLK_W:
        return Key::W;
    case SDLK_A:
        return Key::A;
    case SDLK_S:
        return Key::S;
    case SDLK_D:
        return Key::D;
    case SDLK_R:
        return Key::R;
    case SDLK_V:
        return Key::V;
    case SDLK_F1:
        return Key::F1;
    case SDLK_F2:
        return Key::F2;
    case SDLK_F3:
        return Key::F3;
    case SDLK_F5:
        return Key::F5;
    case SDLK_F11:
        return Key::F11;
    case SDLK_LSHIFT:
        return Key::LeftShift;
    case SDLK_LCTRL:
        return Key::LeftCtrl;
    case SDLK_LALT:
        return Key::LeftAlt;
    case SDLK_RALT:
        return Key::RightAlt;
    case SDLK_UP:
        return Key::Up;
    case SDLK_DOWN:
        return Key::Down;
    case SDLK_LEFT:
        return Key::Left;
    case SDLK_RIGHT:
        return Key::Right;
    default:
        return Key::Unknown;
    }
}

Key map_sdl_scancode(std::uint32_t sdl_scancode) noexcept {
    switch (sdl_scancode) {
    case SDL_SCANCODE_ESCAPE:
        return Key::Escape;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
        return Key::Return;
    case SDL_SCANCODE_SPACE:
        return Key::Space;
    case SDL_SCANCODE_TAB:
        return Key::Tab;
    case SDL_SCANCODE_BACKSPACE:
        return Key::Backspace;
    case SDL_SCANCODE_W:
        return Key::W;
    case SDL_SCANCODE_A:
        return Key::A;
    case SDL_SCANCODE_S:
        return Key::S;
    case SDL_SCANCODE_D:
        return Key::D;
    case SDL_SCANCODE_R:
        return Key::R;
    case SDL_SCANCODE_V:
        return Key::V;
    case SDL_SCANCODE_F1:
        return Key::F1;
    case SDL_SCANCODE_F2:
        return Key::F2;
    case SDL_SCANCODE_F3:
        return Key::F3;
    case SDL_SCANCODE_F5:
        return Key::F5;
    case SDL_SCANCODE_F11:
        return Key::F11;
    case SDL_SCANCODE_LSHIFT:
        return Key::LeftShift;
    case SDL_SCANCODE_LCTRL:
        return Key::LeftCtrl;
    case SDL_SCANCODE_LALT:
        return Key::LeftAlt;
    case SDL_SCANCODE_RALT:
        return Key::RightAlt;
    case SDL_SCANCODE_UP:
        return Key::Up;
    case SDL_SCANCODE_DOWN:
        return Key::Down;
    case SDL_SCANCODE_LEFT:
        return Key::Left;
    case SDL_SCANCODE_RIGHT:
        return Key::Right;
    default:
        return Key::Unknown;
    }
}

MouseButton map_sdl_mouse_button(std::uint8_t sdl_button) noexcept {
    switch (sdl_button) {
    case SDL_BUTTON_LEFT:
        return MouseButton::Left;
    case SDL_BUTTON_RIGHT:
        return MouseButton::Right;
    case SDL_BUTTON_MIDDLE:
        return MouseButton::Middle;
    case SDL_BUTTON_X1:
        return MouseButton::X1;
    case SDL_BUTTON_X2:
        return MouseButton::X2;
    default:
        return MouseButton::Count;
    }
}

void InputStateTracker::reset() noexcept {
    state_.mouse_dx = 0.0f;
    state_.mouse_dy = 0.0f;
    state_.scroll_y = 0.0f;
    state_.latest_input_timestamp_ns = 0;
    state_.mouse_samples.clear();
    state_.keys_down.fill(false);
    state_.keys_pressed.fill(false);
    state_.keys_released.fill(false);
    state_.mouse_down.fill(false);
    state_.mouse_pressed.fill(false);
    state_.mouse_released.fill(false);
}

void InputStateTracker::begin_frame() noexcept {
    state_.mouse_dx = 0.0f;
    state_.mouse_dy = 0.0f;
    state_.scroll_y = 0.0f;
    state_.mouse_samples.clear();
    state_.keys_pressed.fill(false);
    state_.keys_released.fill(false);
    state_.mouse_pressed.fill(false);
    state_.mouse_released.fill(false);
}

void InputStateTracker::on_key(Key key, bool down) noexcept {
    if (key == Key::Unknown || key == Key::Count) {
        return;
    }
    const auto idx = static_cast<std::size_t>(key);
    const bool was_down = state_.keys_down[idx];
    state_.keys_down[idx] = down;
    if (down && !was_down) {
        state_.keys_pressed[idx] = true;
    } else if (!down && was_down) {
        state_.keys_released[idx] = true;
    }
}

void InputStateTracker::on_mouse_button(MouseButton button, bool down) noexcept {
    if (button == MouseButton::Count) {
        return;
    }
    const auto idx = static_cast<std::size_t>(button);
    const bool was_down = state_.mouse_down[idx];
    state_.mouse_down[idx] = down;
    if (down && !was_down) {
        state_.mouse_pressed[idx] = true;
    } else if (!down && was_down) {
        state_.mouse_released[idx] = true;
    }
}

void InputStateTracker::on_mouse_motion(float dx, float dy, std::uint64_t timestamp_ns) {
    if (!std::isfinite(dx) || !std::isfinite(dy)) {
        return;
    }
    state_.mouse_dx += dx;
    state_.mouse_dy += dy;
    state_.latest_input_timestamp_ns = std::max(state_.latest_input_timestamp_ns, timestamp_ns);
    state_.mouse_samples.push_back(RawMouseSample{
        .dx = dx,
        .dy = dy,
        .timestamp_ns = timestamp_ns,
    });
}

void InputStateTracker::on_mouse_wheel(float scroll_y) noexcept {
    if (!std::isfinite(scroll_y)) {
        return;
    }
    state_.scroll_y += scroll_y;
}

void InputStateTracker::on_focus_lost() noexcept {
    // Release all held inputs on focus loss to prevent stuck fire or movement after Alt-Tab.
    for (std::size_t i = 0; i < InputSnapshot::kKeyCount; ++i) {
        if (state_.keys_down[i]) {
            state_.keys_down[i] = false;
            state_.keys_released[i] = true;
        }
    }
    for (std::size_t i = 0; i < InputSnapshot::kMouseCount; ++i) {
        if (state_.mouse_down[i]) {
            state_.mouse_down[i] = false;
            state_.mouse_released[i] = true;
        }
    }
}

} // namespace aim::platform
