#pragma once

#include "core/types.hpp"
#include "math/vk_math.hpp"

#include <cmath>
#include <cstdint>
#include <string>

namespace aim {

inline constexpr float kCmPerInch = 2.54f;
inline constexpr float kMaxPitchRad = math::radians(89.0f);

enum class FovMode : std::uint8_t {
    Horizontal16x9 = 0,
    Vertical,
    HorizontalActual,
};

struct AimConfig {
    float cm_per_360 = 35.0f;
    float mouse_dpi = 800.0f;
    float fov_degrees = 103.0f;
    FovMode fov_mode = FovMode::Horizontal16x9;
    bool invert_y = false;
    bool raw_mouse_input = true;
};

// Exact yaw/pitch radians per raw hardware mouse count with zero acceleration.
inline float radians_per_mouse_count(float cm_per_360, float mouse_dpi) noexcept {
    if (!std::isfinite(cm_per_360) || !std::isfinite(mouse_dpi) || cm_per_360 <= math::kEpsilon ||
        mouse_dpi <= math::kEpsilon) {
        return 0.0f;
    }
    const float inches_per_360 = cm_per_360 / kCmPerInch;
    const float counts_per_360 = inches_per_360 * mouse_dpi;
    return math::kTwoPi / counts_per_360;
}

inline float compute_vertical_fov_rad(float fov_degrees, FovMode mode,
                                      float viewport_aspect) noexcept {
    const float safe_deg = std::isfinite(fov_degrees) ? fov_degrees : 103.0f;
    const float clamped_deg = math::clamp(safe_deg, 20.0f, 160.0f);
    const float fov_rad = math::radians(clamped_deg);
    const float safe_aspect = (std::isfinite(viewport_aspect) && viewport_aspect > math::kEpsilon)
                                  ? viewport_aspect
                                  : (16.0f / 9.0f);
    switch (mode) {
    case FovMode::Vertical:
        return fov_rad;
    case FovMode::Horizontal16x9: {
        constexpr float kAspect16x9 = 16.0f / 9.0f;
        return 2.0f * std::atan(std::tan(fov_rad * 0.5f) / kAspect16x9);
    }
    case FovMode::HorizontalActual:
        return 2.0f * std::atan(std::tan(fov_rad * 0.5f) / safe_aspect);
    }
    return fov_rad;
}

inline float compute_horizontal_fov_deg(float vertical_fov_rad, float viewport_aspect) noexcept {
    const float safe_vfov =
        std::isfinite(vertical_fov_rad)
            ? math::clamp(vertical_fov_rad, math::radians(10.0f), math::radians(170.0f))
            : math::radians(70.5328f);
    const float safe_aspect = (std::isfinite(viewport_aspect) && viewport_aspect > math::kEpsilon)
                                  ? viewport_aspect
                                  : (16.0f / 9.0f);
    const float hfov_rad = 2.0f * std::atan(std::tan(safe_vfov * 0.5f) * safe_aspect);
    return math::degrees(hfov_rad);
}

enum class CrosshairStyle : std::uint8_t {
    Cross = 0,
    Dot,
    Circle,
    CrossDot,
};

struct CrosshairConfig {
    CrosshairStyle style = CrosshairStyle::Cross;
    float size_px = 6.0f;
    float thickness_px = 2.0f;
    float gap_px = 3.0f;
    float outline_px = 1.0f;
    math::vec4 color{0.0f, 1.0f, 0.65f, 0.95f};
    math::vec4 outline_color{0.0f, 0.0f, 0.0f, 0.85f};
    bool hitmarker_enabled = true;
    math::vec4 hitmarker_color{1.0f, 0.95f, 0.25f, 0.95f};
    math::vec4 kill_hitmarker_color{1.0f, 0.25f, 0.25f, 1.0f};
};

enum class PresentMode : std::uint8_t {
    Immediate = 0,
    Mailbox,
    Fifo,
};

enum class WindowMode : std::uint8_t {
    Windowed = 0,
    BorderlessFullscreen = 1, // "Windowed Fullscreen" (native desktop resolution)
    ExclusiveFullscreen = 2,  // True exclusive fullscreen display mode
};

struct VideoConfig {
    // 0 x 0 means Auto (native desktop resolution in fullscreen, screen-fitted size in windowed).
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    WindowMode window_mode = WindowMode::BorderlessFullscreen;
    bool borderless_fullscreen = true; // Kept in sync with window_mode for backwards compatibility
    PresentMode present_mode = PresentMode::Immediate;
    std::uint32_t max_fps = 0; // 0 = uncapped
    std::uint32_t msaa_samples = 4;
    bool show_fps_overlay = true;
    bool show_frametime_graph = false;
    bool viewmodel_enabled = true;
    std::string viewmodel_weapon = "rifle"; // "rifle", "pistol", "minimal"
    float viewmodel_fov_deg = 68.0f;
    std::string selected_arena = "auto"; // "auto", "shooting_range", "desert_courtyard",
                                         // "sky_colosseum", "warehouse", "cyber_lab", "minimal"
};

struct AudioConfig {
    float master_volume = 0.8f;
    float hit_volume = 0.9f;
    float kill_volume = 1.0f;
    float miss_volume = 0.4f;
    float ui_volume = 0.6f;
    bool muted = false;
    std::string hit_sound_asset = "audio/hit.wav";
    std::string kill_sound_asset = "audio/kill.wav";
    std::string miss_sound_asset = "audio/miss.wav";
    std::string countdown_sound_asset = "audio/countdown.wav";
    std::string ui_click_sound_asset = "audio/ui_click.wav";
};

struct AppConfig {
    AimConfig aim;
    CrosshairConfig crosshair;
    VideoConfig video;
    AudioConfig audio;
    std::string active_profile = "default";
    std::string scenarios_dir = "scenarios";
    std::string playlists_dir = "playlists";
    std::string assets_dir = "assets";
    std::string stats_dir = "user_data/stats";
};

} // namespace aim
