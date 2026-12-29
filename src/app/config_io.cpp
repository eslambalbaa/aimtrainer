#include "config_io.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>

namespace aim::app {
namespace {

using Json = nlohmann::json;

std::string fov_mode_to_string(FovMode mode) {
    switch (mode) {
    case FovMode::Horizontal16x9:
        return "horizontal_16x9";
    case FovMode::Vertical:
        return "vertical";
    case FovMode::HorizontalActual:
        return "horizontal_actual";
    }
    return "horizontal_16x9";
}

FovMode fov_mode_from_string(const std::string& s) {
    if (s == "vertical") {
        return FovMode::Vertical;
    }
    if (s == "horizontal_actual") {
        return FovMode::HorizontalActual;
    }
    return FovMode::Horizontal16x9;
}

std::string crosshair_style_to_string(CrosshairStyle style) {
    switch (style) {
    case CrosshairStyle::Cross:
        return "cross";
    case CrosshairStyle::Dot:
        return "dot";
    case CrosshairStyle::Circle:
        return "circle";
    case CrosshairStyle::CrossDot:
        return "cross_dot";
    }
    return "cross";
}

CrosshairStyle crosshair_style_from_string(const std::string& s) {
    if (s == "dot") {
        return CrosshairStyle::Dot;
    }
    if (s == "circle") {
        return CrosshairStyle::Circle;
    }
    if (s == "cross_dot") {
        return CrosshairStyle::CrossDot;
    }
    return CrosshairStyle::Cross;
}

std::string window_mode_to_string(WindowMode mode) {
    switch (mode) {
    case WindowMode::Windowed:
        return "windowed";
    case WindowMode::BorderlessFullscreen:
        return "borderless_fullscreen";
    case WindowMode::ExclusiveFullscreen:
        return "fullscreen";
    }
    return "borderless_fullscreen";
}

WindowMode window_mode_from_string(const std::string& s) {
    if (s == "windowed") {
        return WindowMode::Windowed;
    }
    if (s == "fullscreen" || s == "exclusive_fullscreen") {
        return WindowMode::ExclusiveFullscreen;
    }
    return WindowMode::BorderlessFullscreen;
}

std::string present_mode_to_string(PresentMode mode) {
    switch (mode) {
    case PresentMode::Immediate:
        return "immediate";
    case PresentMode::Mailbox:
        return "mailbox";
    case PresentMode::Fifo:
        return "fifo";
    }
    return "immediate";
}

PresentMode present_mode_from_string(const std::string& s) {
    if (s == "mailbox") {
        return PresentMode::Mailbox;
    }
    if (s == "fifo") {
        return PresentMode::Fifo;
    }
    return PresentMode::Immediate;
}

Json vec4_to_json(const math::vec4& v) {
    return Json::array({v.x, v.y, v.z, v.w});
}

void json_to_vec4(const Json& obj, const char* key, math::vec4& target) {
    if (obj.contains(key) && obj[key].is_array() && obj[key].size() == 4) {
        target.x = obj[key][0].get<float>();
        target.y = obj[key][1].get<float>();
        target.z = obj[key][2].get<float>();
        target.w = obj[key][3].get<float>();
    }
}

float sanitize_finite(float v, float fallback, float lo, float hi) noexcept {
    return std::isfinite(v) ? math::clamp(v, lo, hi) : fallback;
}

void sanitize_color(math::vec4& c, const math::vec4& fallback) noexcept {
    c.x = sanitize_finite(c.x, fallback.x, 0.0f, 1.0f);
    c.y = sanitize_finite(c.y, fallback.y, 0.0f, 1.0f);
    c.z = sanitize_finite(c.z, fallback.z, 0.0f, 1.0f);
    c.w = sanitize_finite(c.w, fallback.w, 0.0f, 1.0f);
}

void read_u32_opt(const Json& obj, const char* key, std::uint32_t& target) {
    if (!obj.contains(key) || obj[key].is_null()) {
        return;
    }
    const Json& val = obj[key];
    if (!val.is_number_integer() && !val.is_number_unsigned()) {
        throw std::runtime_error(std::string("field '") + key + "' must be an integer");
    }
    if (val.is_number_unsigned()) {
        const std::uint64_t u = val.get<std::uint64_t>();
        target = u > static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max())
                     ? std::numeric_limits<std::uint32_t>::max()
                     : static_cast<std::uint32_t>(u);
    } else {
        const std::int64_t s = val.get<std::int64_t>();
        target = s < 0 ? 0u : static_cast<std::uint32_t>(s);
    }
}

void sanitize_app_config(AppConfig& out_config) noexcept {
    const AppConfig defaults;
    out_config.aim.cm_per_360 =
        sanitize_finite(out_config.aim.cm_per_360, defaults.aim.cm_per_360, 1.0f, 300.0f);
    out_config.aim.mouse_dpi =
        sanitize_finite(out_config.aim.mouse_dpi, defaults.aim.mouse_dpi, 50.0f, 64000.0f);
    out_config.aim.fov_degrees =
        sanitize_finite(out_config.aim.fov_degrees, defaults.aim.fov_degrees, 20.0f, 160.0f);
    out_config.crosshair.size_px =
        sanitize_finite(out_config.crosshair.size_px, defaults.crosshair.size_px, 1.0f, 64.0f);
    out_config.crosshair.thickness_px = sanitize_finite(
        out_config.crosshair.thickness_px, defaults.crosshair.thickness_px, 1.0f, 16.0f);
    out_config.crosshair.gap_px =
        sanitize_finite(out_config.crosshair.gap_px, defaults.crosshair.gap_px, 0.0f, 64.0f);
    out_config.crosshair.outline_px =
        sanitize_finite(out_config.crosshair.outline_px, defaults.crosshair.outline_px, 0.0f, 8.0f);
    sanitize_color(out_config.crosshair.color, defaults.crosshair.color);
    sanitize_color(out_config.crosshair.outline_color, defaults.crosshair.outline_color);
    sanitize_color(out_config.crosshair.hitmarker_color, defaults.crosshair.hitmarker_color);
    sanitize_color(out_config.crosshair.kill_hitmarker_color,
                   defaults.crosshair.kill_hitmarker_color);
    out_config.audio.master_volume =
        sanitize_finite(out_config.audio.master_volume, defaults.audio.master_volume, 0.0f, 2.0f);
    out_config.audio.hit_volume =
        sanitize_finite(out_config.audio.hit_volume, defaults.audio.hit_volume, 0.0f, 2.0f);
    out_config.audio.kill_volume =
        sanitize_finite(out_config.audio.kill_volume, defaults.audio.kill_volume, 0.0f, 2.0f);
    out_config.audio.miss_volume =
        sanitize_finite(out_config.audio.miss_volume, defaults.audio.miss_volume, 0.0f, 2.0f);
    out_config.audio.ui_volume =
        sanitize_finite(out_config.audio.ui_volume, defaults.audio.ui_volume, 0.0f, 2.0f);
    if (out_config.video.width == 0u || out_config.video.height == 0u) {
        out_config.video.width = 0u;
        out_config.video.height = 0u;
    } else {
        out_config.video.width = std::clamp(out_config.video.width, 640u, 7680u);
        out_config.video.height = std::clamp(out_config.video.height, 480u, 4320u);
    }
    out_config.video.borderless_fullscreen =
        (out_config.video.window_mode == WindowMode::BorderlessFullscreen);
    if (out_config.video.max_fps > 0u) {
        out_config.video.max_fps = std::clamp(out_config.video.max_fps, 30u, 2000u);
    }
    out_config.video.viewmodel_fov_deg = sanitize_finite(
        out_config.video.viewmodel_fov_deg, defaults.video.viewmodel_fov_deg, 45.0f, 90.0f);
    if (out_config.video.viewmodel_weapon != "rifle" &&
        out_config.video.viewmodel_weapon != "pistol" &&
        out_config.video.viewmodel_weapon != "minimal") {
        out_config.video.viewmodel_weapon = defaults.video.viewmodel_weapon;
    }
    if (out_config.video.selected_arena != "auto" &&
        out_config.video.selected_arena != "shooting_range" &&
        out_config.video.selected_arena != "desert_courtyard" &&
        out_config.video.selected_arena != "sky_colosseum" &&
        out_config.video.selected_arena != "warehouse" &&
        out_config.video.selected_arena != "cyber_lab" &&
        out_config.video.selected_arena != "minimal") {
        out_config.video.selected_arena = defaults.video.selected_arena;
    }
    if (out_config.video.msaa_samples != 1u && out_config.video.msaa_samples != 2u &&
        out_config.video.msaa_samples != 4u && out_config.video.msaa_samples != 8u) {
        out_config.video.msaa_samples = defaults.video.msaa_samples;
    }
}

template <typename T> void read_opt(const Json& obj, const char* key, T& target) {
    if (obj.contains(key) && !obj[key].is_null()) {
        target = obj[key].get<T>();
    }
}

} // namespace

Status load_app_config(const std::filesystem::path& path, AppConfig& out_config) {
    out_config = AppConfig{};
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return Status::ok_status();
    }

    std::ifstream in(path);
    if (!in.is_open()) {
        return Status::error(ErrorCode::IoError, "Failed to open config file: " + path.string());
    }

    Json root;
    try {
        in >> root;
    } catch (const std::exception& ex) {
        return Status::error(ErrorCode::ParseError,
                             "Invalid config JSON (" + path.string() + "): " + ex.what());
    }

    if (!root.is_object()) {
        return Status::error(ErrorCode::ValidationFailed, "Config JSON root must be an object");
    }

    try {
        if (root.contains("aim") && root["aim"].is_object()) {
            const Json& a = root["aim"];
            read_opt(a, "cm_per_360", out_config.aim.cm_per_360);
            read_opt(a, "mouse_dpi", out_config.aim.mouse_dpi);
            read_opt(a, "fov_degrees", out_config.aim.fov_degrees);
            if (a.contains("fov_mode") && a["fov_mode"].is_string()) {
                out_config.aim.fov_mode = fov_mode_from_string(a["fov_mode"].get<std::string>());
            }
            read_opt(a, "invert_y", out_config.aim.invert_y);
            read_opt(a, "raw_mouse_input", out_config.aim.raw_mouse_input);
        }

        if (root.contains("crosshair") && root["crosshair"].is_object()) {
            const Json& c = root["crosshair"];
            if (c.contains("style") && c["style"].is_string()) {
                out_config.crosshair.style =
                    crosshair_style_from_string(c["style"].get<std::string>());
            }
            read_opt(c, "size_px", out_config.crosshair.size_px);
            read_opt(c, "thickness_px", out_config.crosshair.thickness_px);
            read_opt(c, "gap_px", out_config.crosshair.gap_px);
            read_opt(c, "outline_px", out_config.crosshair.outline_px);
            json_to_vec4(c, "color", out_config.crosshair.color);
            json_to_vec4(c, "outline_color", out_config.crosshair.outline_color);
            read_opt(c, "hitmarker_enabled", out_config.crosshair.hitmarker_enabled);
            json_to_vec4(c, "hitmarker_color", out_config.crosshair.hitmarker_color);
            json_to_vec4(c, "kill_hitmarker_color", out_config.crosshair.kill_hitmarker_color);
        }

        if (root.contains("video") && root["video"].is_object()) {
            const Json& v = root["video"];
            read_u32_opt(v, "width", out_config.video.width);
            read_u32_opt(v, "height", out_config.video.height);
            if (v.contains("window_mode") && v["window_mode"].is_string()) {
                out_config.video.window_mode =
                    window_mode_from_string(v["window_mode"].get<std::string>());
                out_config.video.borderless_fullscreen =
                    (out_config.video.window_mode == WindowMode::BorderlessFullscreen);
            } else if (v.contains("borderless_fullscreen") &&
                       v["borderless_fullscreen"].is_boolean()) {
                out_config.video.borderless_fullscreen = v["borderless_fullscreen"].get<bool>();
                out_config.video.window_mode = out_config.video.borderless_fullscreen
                                                   ? WindowMode::BorderlessFullscreen
                                                   : WindowMode::Windowed;
            }
            if (v.contains("present_mode") && v["present_mode"].is_string()) {
                out_config.video.present_mode =
                    present_mode_from_string(v["present_mode"].get<std::string>());
            }
            read_u32_opt(v, "max_fps", out_config.video.max_fps);
            read_u32_opt(v, "msaa_samples", out_config.video.msaa_samples);
            read_opt(v, "show_fps_overlay", out_config.video.show_fps_overlay);
            read_opt(v, "show_frametime_graph", out_config.video.show_frametime_graph);
            read_opt(v, "viewmodel_enabled", out_config.video.viewmodel_enabled);
            read_opt(v, "viewmodel_weapon", out_config.video.viewmodel_weapon);
            read_opt(v, "viewmodel_fov_deg", out_config.video.viewmodel_fov_deg);
            read_opt(v, "selected_arena", out_config.video.selected_arena);
        }

        if (root.contains("audio") && root["audio"].is_object()) {
            const Json& au = root["audio"];
            read_opt(au, "master_volume", out_config.audio.master_volume);
            read_opt(au, "hit_volume", out_config.audio.hit_volume);
            read_opt(au, "kill_volume", out_config.audio.kill_volume);
            read_opt(au, "miss_volume", out_config.audio.miss_volume);
            read_opt(au, "ui_volume", out_config.audio.ui_volume);
            read_opt(au, "muted", out_config.audio.muted);
            read_opt(au, "hit_sound_asset", out_config.audio.hit_sound_asset);
            read_opt(au, "kill_sound_asset", out_config.audio.kill_sound_asset);
            read_opt(au, "miss_sound_asset", out_config.audio.miss_sound_asset);
            read_opt(au, "countdown_sound_asset", out_config.audio.countdown_sound_asset);
            read_opt(au, "ui_click_sound_asset", out_config.audio.ui_click_sound_asset);
        }

        read_opt(root, "active_profile", out_config.active_profile);
        read_opt(root, "scenarios_dir", out_config.scenarios_dir);
        read_opt(root, "playlists_dir", out_config.playlists_dir);
        read_opt(root, "assets_dir", out_config.assets_dir);
        read_opt(root, "stats_dir", out_config.stats_dir);
    } catch (const std::exception& ex) {
        out_config = AppConfig{};
        return Status::error(ErrorCode::ValidationFailed,
                             "Invalid config field type: " + std::string(ex.what()));
    }

    sanitize_app_config(out_config);
    return Status::ok_status();
}

Status save_app_config(const std::filesystem::path& path, const AppConfig& input_config) {
    AppConfig config = input_config;
    sanitize_app_config(config);
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return Status::error(ErrorCode::IoError,
                                 "Failed to create config directory: " + ec.message());
        }
    }

    const Json root{
        {"active_profile", config.active_profile},
        {"scenarios_dir", config.scenarios_dir},
        {"playlists_dir", config.playlists_dir},
        {"assets_dir", config.assets_dir},
        {"stats_dir", config.stats_dir},
        {"aim",
         {
             {"cm_per_360", config.aim.cm_per_360},
             {"mouse_dpi", config.aim.mouse_dpi},
             {"fov_degrees", config.aim.fov_degrees},
             {"fov_mode", fov_mode_to_string(config.aim.fov_mode)},
             {"invert_y", config.aim.invert_y},
             {"raw_mouse_input", config.aim.raw_mouse_input},
         }},
        {"crosshair",
         {
             {"style", crosshair_style_to_string(config.crosshair.style)},
             {"size_px", config.crosshair.size_px},
             {"thickness_px", config.crosshair.thickness_px},
             {"gap_px", config.crosshair.gap_px},
             {"outline_px", config.crosshair.outline_px},
             {"color", vec4_to_json(config.crosshair.color)},
             {"outline_color", vec4_to_json(config.crosshair.outline_color)},
             {"hitmarker_enabled", config.crosshair.hitmarker_enabled},
             {"hitmarker_color", vec4_to_json(config.crosshair.hitmarker_color)},
             {"kill_hitmarker_color", vec4_to_json(config.crosshair.kill_hitmarker_color)},
         }},
        {"video",
         {
             {"width", config.video.width},
             {"height", config.video.height},
             {"window_mode", window_mode_to_string(config.video.window_mode)},
             {"borderless_fullscreen", config.video.borderless_fullscreen},
             {"present_mode", present_mode_to_string(config.video.present_mode)},
             {"max_fps", config.video.max_fps},
             {"msaa_samples", config.video.msaa_samples},
             {"show_fps_overlay", config.video.show_fps_overlay},
             {"show_frametime_graph", config.video.show_frametime_graph},
             {"viewmodel_enabled", config.video.viewmodel_enabled},
             {"viewmodel_weapon", config.video.viewmodel_weapon},
             {"viewmodel_fov_deg", config.video.viewmodel_fov_deg},
             {"selected_arena", config.video.selected_arena},
         }},
        {"audio",
         {
             {"master_volume", config.audio.master_volume},
             {"hit_volume", config.audio.hit_volume},
             {"kill_volume", config.audio.kill_volume},
             {"miss_volume", config.audio.miss_volume},
             {"ui_volume", config.audio.ui_volume},
             {"muted", config.audio.muted},
             {"hit_sound_asset", config.audio.hit_sound_asset},
             {"kill_sound_asset", config.audio.kill_sound_asset},
             {"miss_sound_asset", config.audio.miss_sound_asset},
             {"countdown_sound_asset", config.audio.countdown_sound_asset},
             {"ui_click_sound_asset", config.audio.ui_click_sound_asset},
         }},
    };

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return Status::error(ErrorCode::IoError, "Failed to write config file: " + path.string());
    }
    out << root.dump(2) << '\n';
    if (!out.good()) {
        return Status::error(ErrorCode::IoError, "Failed to flush config file: " + path.string());
    }
    return Status::ok_status();
}

} // namespace aim::app
