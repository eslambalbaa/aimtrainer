#pragma once

#include "core/app_config.hpp"
#include "core/i_renderer.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace aim {

inline constexpr const char* kAutoArenaId = "auto";
inline constexpr const char* kAutoArenaDisplayName = "Scenario Default";
inline constexpr const char* kDefaultArenaId = "shooting_range";
inline constexpr const char* kDefaultWeaponId = "rifle";

struct ArenaSpecInfo {
    const char* id = "";
    const char* display_name = "";
    const char* glb_filename = "";
    const char* asset_path_token = "";
    std::array<const char*, 2> grid_materials{nullptr, nullptr};
    std::size_t grid_material_count = 0;

    DirectionalLight sun{};
    math::vec3 sky_ambient{};
    math::vec3 ground_ambient{};
    math::vec4 clear_color{};
    float exposure = 1.0f;
    float fog_strength = 0.0f;
    std::array<PointLight, 4> point_lights{};
    std::size_t point_light_count = 0;

    [[nodiscard]] EnvironmentLighting build_lighting() const {
        EnvironmentLighting l;
        l.sun = sun;
        l.sky_ambient = sky_ambient;
        l.ground_ambient = ground_ambient;
        l.clear_color = clear_color;
        l.exposure = exposure;
        l.fog_strength = fog_strength;
        l.point_lights.reserve(point_light_count);
        for (std::size_t i = 0; i < point_light_count; ++i) {
            l.point_lights.push_back(point_lights[i]);
        }
        return l;
    }

    [[nodiscard]] constexpr bool
    uses_procedural_grid(std::string_view material_name) const noexcept {
        for (std::size_t i = 0; i < grid_material_count; ++i) {
            if (grid_materials[i] != nullptr && material_name == grid_materials[i]) {
                return true;
            }
        }
        return false;
    }
};

inline constexpr std::array<ArenaSpecInfo, 6> kArenaCatalog{{
    // Tactical indoor shooting range: crisp neutral LED bay lights.
    {
        "shooting_range",
        "Tactical Shooting Range",
        "arena_shooting_range.glb",
        "shooting_range",
        {nullptr, nullptr},
        0,
        DirectionalLight{{-0.28f, -0.90f, -0.34f}, 2.60f, {0.98f, 0.98f, 0.96f}},
        {0.24f, 0.26f, 0.30f},
        {0.13f, 0.13f, 0.14f},
        {0.08f, 0.09f, 0.11f, 1.0f},
        1.12f,
        0.16f,
        {
            PointLight{{0.0f, 9.0f, -6.0f}, 28.0f, {0.96f, 0.98f, 1.0f}, 26.0f},
            PointLight{{0.0f, 9.0f, 0.0f}, 28.0f, {0.96f, 0.98f, 1.0f}, 22.0f},
            PointLight{{0.0f, 9.0f, 6.0f}, 26.0f, {0.98f, 0.96f, 0.92f}, 18.0f},
            PointLight{},
        },
        3,
    },
    // Warm golden sunlit Mediterranean courtyard with open blue daylight sky.
    {
        "desert_courtyard",
        "Desert Courtyard",
        "arena_desert_courtyard.glb",
        "desert_courtyard",
        {nullptr, nullptr},
        0,
        DirectionalLight{{-0.38f, -0.78f, -0.49f}, 3.60f, {1.0f, 0.94f, 0.80f}},
        {0.36f, 0.46f, 0.62f},
        {0.26f, 0.21f, 0.15f},
        {0.38f, 0.62f, 0.90f, 1.0f},
        1.05f,
        0.10f,
        {
            PointLight{{-8.5f, 3.3f, -5.0f}, 16.0f, {1.0f, 0.78f, 0.42f}, 6.0f},
            PointLight{{8.5f, 3.3f, -5.0f}, 16.0f, {1.0f, 0.78f, 0.42f}, 6.0f},
            PointLight{},
            PointLight{},
        },
        2,
    },
    // Open-air sunlit marble colosseum floating high in a crisp azure sky.
    {
        "sky_colosseum",
        "Sky Colosseum (Open Air)",
        "arena_sky_colosseum.glb",
        "sky_colosseum",
        {nullptr, nullptr},
        0,
        DirectionalLight{{-0.34f, -0.76f, -0.55f}, 3.85f, {1.0f, 0.96f, 0.88f}},
        {0.42f, 0.56f, 0.76f},
        {0.26f, 0.25f, 0.24f},
        {0.32f, 0.60f, 0.93f, 1.0f},
        1.02f,
        0.08f,
        {
            PointLight{{-7.8f, 2.5f, -15.1f}, 14.0f, {0.22f, 0.86f, 1.0f}, 8.0f},
            PointLight{{7.8f, 2.5f, -15.1f}, 14.0f, {0.22f, 0.86f, 1.0f}, 8.0f},
            PointLight{},
            PointLight{},
        },
        2,
    },
    // Industrial high-bay warehouse with warm overhead sodium lamps.
    {
        "warehouse",
        "Industrial Warehouse",
        "arena_warehouse.glb",
        "warehouse",
        {nullptr, nullptr},
        0,
        DirectionalLight{{-0.25f, -0.92f, -0.30f}, 1.85f, {0.96f, 0.92f, 0.86f}},
        {0.18f, 0.21f, 0.25f},
        {0.10f, 0.10f, 0.11f},
        {0.06f, 0.07f, 0.08f, 1.0f},
        1.12f,
        0.22f,
        {
            PointLight{{0.0f, 8.6f, -5.5f}, 28.0f, {1.0f, 0.88f, 0.72f}, 28.0f},
            PointLight{{-5.5f, 8.6f, 0.0f}, 24.0f, {1.0f, 0.86f, 0.68f}, 18.0f},
            PointLight{{5.5f, 8.6f, 0.0f}, 24.0f, {1.0f, 0.86f, 0.68f}, 18.0f},
            PointLight{{0.0f, 8.6f, 5.5f}, 24.0f, {0.95f, 0.90f, 0.82f}, 16.0f},
        },
        4,
    },
    // Sleek dark high-contrast esports training arena.
    {
        "cyber_lab",
        "Cyber Esports Lab",
        "arena_cyber_lab.glb",
        "cyber_lab",
        {"ArenaFloorMat", nullptr},
        1,
        DirectionalLight{{-0.30f, -0.88f, -0.36f}, 2.50f, {0.92f, 0.97f, 1.0f}},
        {0.16f, 0.22f, 0.30f},
        {0.07f, 0.09f, 0.13f},
        {0.04f, 0.05f, 0.08f, 1.0f},
        1.10f,
        0.26f,
        {
            PointLight{{0.0f, 9.2f, -5.0f}, 28.0f, {0.55f, 0.92f, 1.0f}, 24.0f},
            PointLight{{0.0f, 9.2f, 4.0f}, 26.0f, {1.0f, 0.62f, 0.44f}, 16.0f},
            PointLight{},
            PointLight{},
        },
        2,
    },
    // Classic distraction-free pro grid studio.
    {
        "minimal",
        "Minimal Pro Grid",
        "arena_minimal.glb",
        "arena_minimal",
        {"ArenaWallMat", "ArenaFloorMat"},
        2,
        DirectionalLight{{-0.32f, -0.86f, -0.39f}, 2.75f, {1.0f, 0.98f, 0.94f}},
        {0.22f, 0.26f, 0.34f},
        {0.09f, 0.11f, 0.14f},
        {0.05f, 0.06f, 0.09f, 1.0f},
        1.08f,
        0.28f,
        {
            PointLight{{0.0f, 9.5f, -5.0f}, 30.0f, {0.90f, 0.96f, 1.0f}, 22.0f},
            PointLight{{0.0f, 9.5f, 5.0f}, 30.0f, {0.95f, 0.96f, 1.0f}, 16.0f},
            PointLight{},
            PointLight{},
        },
        2,
    },
}};

struct WeaponSpecInfo {
    const char* id = "";
    const char* display_name = "";
    const char* glb_filename = "";
    float right_offset = 0.22f;
    float down_offset = 0.19f;
    float forward_offset = 0.48f;
    float scale = 1.0f;
    float recoil_back = 0.042f;
    float recoil_pitch = 0.075f;
};

inline constexpr std::array<WeaponSpecInfo, 3> kWeaponCatalog{{
    {"rifle", "HK 416 Tactical Rifle", "viewmodel_rifle.glb", 0.22f, 0.19f, 0.48f, 0.86f, 0.042f,
     0.075f},
    {"pistol", "TTI Combat Master Pistol", "viewmodel_pistol.glb", 0.18f, 0.16f, 0.36f, 1.00f,
     0.032f, 0.14f},
    {"minimal", "Minimal Trainer", "viewmodel_minimal.glb", 0.22f, 0.20f, 0.42f, 1.00f, 0.042f,
     0.075f},
}};

[[nodiscard]] inline constexpr const ArenaSpecInfo*
find_arena_spec(std::string_view arena_id) noexcept {
    for (const ArenaSpecInfo& spec : kArenaCatalog) {
        if (arena_id == spec.id) {
            return &spec;
        }
    }
    return nullptr;
}

[[nodiscard]] inline constexpr const ArenaSpecInfo&
arena_spec_or_default(std::string_view arena_id) noexcept {
    if (const ArenaSpecInfo* spec = find_arena_spec(arena_id); spec != nullptr) {
        return *spec;
    }
    return kArenaCatalog[0];
}

[[nodiscard]] inline constexpr bool is_valid_arena_selection(std::string_view arena_id) noexcept {
    return arena_id == kAutoArenaId || find_arena_spec(arena_id) != nullptr;
}

[[nodiscard]] inline constexpr std::string_view
arena_id_from_asset_path(std::string_view asset_path) noexcept {
    for (const ArenaSpecInfo& spec : kArenaCatalog) {
        if (asset_path.find(spec.asset_path_token) != std::string_view::npos) {
            return spec.id;
        }
    }
    return kDefaultArenaId;
}

[[nodiscard]] inline constexpr const WeaponSpecInfo*
find_weapon_spec(std::string_view weapon_id) noexcept {
    for (const WeaponSpecInfo& spec : kWeaponCatalog) {
        if (weapon_id == spec.id) {
            return &spec;
        }
    }
    return nullptr;
}

[[nodiscard]] inline constexpr const WeaponSpecInfo&
weapon_spec_or_default(std::string_view weapon_id) noexcept {
    if (const WeaponSpecInfo* spec = find_weapon_spec(weapon_id); spec != nullptr) {
        return *spec;
    }
    return kWeaponCatalog[0];
}

[[nodiscard]] inline constexpr bool is_valid_weapon_id(std::string_view weapon_id) noexcept {
    return find_weapon_spec(weapon_id) != nullptr;
}

[[nodiscard]] inline constexpr std::string_view window_mode_label(WindowMode mode) noexcept {
    switch (mode) {
    case WindowMode::Windowed:
        return "Windowed";
    case WindowMode::BorderlessFullscreen:
        return "Windowed Fullscreen";
    case WindowMode::ExclusiveFullscreen:
        return "Fullscreen";
    }
    return "Windowed";
}

} // namespace aim
