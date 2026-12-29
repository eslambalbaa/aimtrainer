#pragma once

#include "core/app_config.hpp"
#include "core/result.hpp"
#include "core/types.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aim {

enum class Key : std::uint16_t {
    Unknown = 0,
    Escape,
    Return,
    Space,
    Tab,
    Backspace,
    W,
    A,
    S,
    D,
    R,
    V,
    F1,
    F2,
    F3,
    F5,
    F11,
    LeftShift,
    LeftCtrl,
    LeftAlt,
    RightAlt,
    Up,
    Down,
    Left,
    Right,
    Count,
};

enum class MouseButton : std::uint8_t {
    Left = 0,
    Right,
    Middle,
    X1,
    X2,
    Count,
};

struct RawMouseSample {
    float dx = 0.0f;
    float dy = 0.0f;
    std::uint64_t timestamp_ns = 0;
};

struct InputSnapshot {
    static constexpr std::size_t kKeyCount = static_cast<std::size_t>(Key::Count);
    static constexpr std::size_t kMouseCount = static_cast<std::size_t>(MouseButton::Count);

    float mouse_dx = 0.0f;
    float mouse_dy = 0.0f;
    float scroll_y = 0.0f;
    std::uint64_t latest_input_timestamp_ns = 0;
    std::vector<RawMouseSample> mouse_samples;

    std::array<bool, kKeyCount> keys_down{};
    std::array<bool, kKeyCount> keys_pressed{};
    std::array<bool, kKeyCount> keys_released{};

    std::array<bool, kMouseCount> mouse_down{};
    std::array<bool, kMouseCount> mouse_pressed{};
    std::array<bool, kMouseCount> mouse_released{};

    [[nodiscard]] bool is_key_down(Key k) const noexcept {
        return keys_down[static_cast<std::size_t>(k)];
    }
    [[nodiscard]] bool was_key_pressed(Key k) const noexcept {
        return keys_pressed[static_cast<std::size_t>(k)];
    }
    [[nodiscard]] bool was_key_released(Key k) const noexcept {
        return keys_released[static_cast<std::size_t>(k)];
    }
    [[nodiscard]] bool is_mouse_down(MouseButton b) const noexcept {
        return mouse_down[static_cast<std::size_t>(b)];
    }
    [[nodiscard]] bool was_mouse_pressed(MouseButton b) const noexcept {
        return mouse_pressed[static_cast<std::size_t>(b)];
    }
    [[nodiscard]] bool was_mouse_released(MouseButton b) const noexcept {
        return mouse_released[static_cast<std::size_t>(b)];
    }
};

struct DisplayResolution {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float refresh_hz = 0.0f;
    bool native = false;
};

struct WindowDesc {
    std::string title = "aimtrainer";
    // 0 x 0 automatically fits the active monitor (native in fullscreen, clamped in windowed).
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool resizable = true;
    WindowMode window_mode = WindowMode::BorderlessFullscreen;
    bool borderless_fullscreen = true;
    bool start_hidden = false;
    std::string icon_path;
};

// Opaque event hook so UI backends can observe native platform events without
// coupling IPlatform to UI headers or leaking OS/SDL headers into include/core/.
using RawPlatformEventHook = std::function<bool(const void* native_event)>;

class IPlatform : public NonCopyable {
public:
    virtual ~IPlatform() = default;

    virtual Status initialize(const WindowDesc& desc) = 0;
    virtual void shutdown() = 0;

    // Polls OS events and populates raw unaccelerated input deltas for the current frame.
    // Returns false when the user or OS requests application exit.
    virtual bool poll_events(InputSnapshot& out_input) = 0;

    // Enables OS-level raw relative mouse mode (zero pointer acceleration or screen-edge clamp).
    virtual Status set_relative_mouse_mode(bool enabled) = 0;
    [[nodiscard]] virtual bool is_relative_mouse_mode() const = 0;
    virtual void set_raw_mouse_input(bool enabled) { (void)enabled; }

    [[nodiscard]] virtual Extent2D framebuffer_extent() const = 0;
    [[nodiscard]] virtual Extent2D window_extent() const = 0;
    [[nodiscard]] virtual Extent2D native_display_extent() const { return framebuffer_extent(); }
    [[nodiscard]] virtual std::vector<DisplayResolution> available_resolutions() const {
        return {};
    }
    [[nodiscard]] virtual float display_scale() const = 0;
    [[nodiscard]] virtual bool is_minimized() const = 0;
    [[nodiscard]] virtual bool is_focused() const = 0;
    virtual void focus_window() {}
    virtual void show_window() {}

    virtual Status set_borderless_fullscreen(bool enabled) = 0;
    virtual Status apply_display_settings(WindowMode mode, std::uint32_t width,
                                          std::uint32_t height) {
        (void)width;
        (void)height;
        return set_borderless_fullscreen(mode != WindowMode::Windowed);
    }
    [[nodiscard]] virtual std::uint64_t now_ns() const = 0;

    // Opaque Vulkan surface bridge: avoids exposing <vulkan/vulkan.h> or OS window handles here.
    [[nodiscard]] virtual std::vector<std::string> required_vulkan_instance_extensions() const = 0;
    virtual Status create_vulkan_surface(void* vk_instance, void** out_vk_surface) const = 0;

    // Opaque native window pointer (SDL_Window*) strictly for UI backend initialization.
    [[nodiscard]] virtual void* native_window_handle() const = 0;
    virtual void set_raw_event_hook(RawPlatformEventHook hook) = 0;
};

std::unique_ptr<IPlatform> create_platform();

} // namespace aim
