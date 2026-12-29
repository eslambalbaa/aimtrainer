#pragma once

#include "core/i_movement.hpp"
#include "core/result.hpp"
#include "core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aim {

enum class ScenarioMode : std::uint8_t {
    Clicking = 0,
    Tracking,
    Switching,
};

struct SpawnRule {
    std::string pattern = "random_volume";
    math::AABB volume = math::AABB::from_center_extents({0.0f, 2.5f, -4.0f}, {4.5f, 2.0f, 0.5f});
    std::uint32_t grid_cols = 4;
    std::uint32_t grid_rows = 4;
    float grid_spacing = 1.2f;
    float min_target_separation = 0.6f;
    std::uint32_t simultaneous_targets = 3;
    float respawn_delay_s = 0.0f;
    std::vector<math::vec3> fixed_points;
};

struct TargetArchetype {
    std::string id = "default";
    HitShapeType shape = HitShapeType::Sphere;
    float radius = 0.35f;
    float half_height = 0.45f;
    bool headshot_only = false;
    std::string mesh_asset;
    float max_hp = 1.0f;
    float hp_regen_per_sec = 0.0f;
    float regen_delay_s = 0.0f;
    math::vec4 color{0.15f, 0.85f, 0.95f, 1.0f};
    float spawn_weight = 1.0f;
    MovementParams movement;
};

struct WeaponProfile {
    bool automatic = false;
    float fire_rate_hz = 10.0f;
    float damage_per_hit = 1.0f;
    bool continuous_beam = false;
    float spread_rad = 0.0f;
    std::uint32_t magazine_size = 0; // 0 = infinite
    float reload_time_s = 0.0f;
};

struct ScoringRule {
    float points_per_hit = 100.0f;
    float points_per_kill = 0.0f;
    float points_per_miss = 0.0f;
    float points_per_second_on_target = 100.0f;
    bool multiply_by_accuracy = true;
};

struct ArenaSpec {
    std::string model_asset;
    math::vec3 room_half_extents{12.0f, 6.0f, 14.0f};
    math::vec3 player_spawn{0.0f, 1.7f, 8.0f};
    float player_initial_yaw_deg = 0.0f;
    float player_initial_pitch_deg = 0.0f;
    bool allow_player_movement = false;
};

struct ScenarioDefinition {
    std::uint32_t schema_version = 1;
    std::string id;
    std::string name;
    std::string description;
    std::string author;
    std::vector<std::string> tags;
    ScenarioMode mode = ScenarioMode::Clicking;
    float duration_seconds = 60.0f;
    float countdown_seconds = 3.0f;
    ArenaSpec arena;
    WeaponProfile weapon;
    SpawnRule spawn;
    ScoringRule scoring;
    std::vector<TargetArchetype> targets;
    std::filesystem::path source_path;
    std::uint64_t content_hash = 0;
};

struct PlaylistEntry {
    std::string scenario_id;
    std::uint32_t play_count = 1;
};

struct PlaylistDefinition {
    std::uint32_t schema_version = 1;
    std::string id;
    std::string name;
    std::string description;
    std::vector<PlaylistEntry> entries;
    std::filesystem::path source_path;
    std::uint64_t content_hash = 0;
};

struct HotReloadEvent {
    std::vector<std::string> modified_scenario_ids;
    std::vector<std::string> modified_playlist_ids;
    std::vector<std::string> errors;

    [[nodiscard]] bool has_changes() const noexcept {
        return !modified_scenario_ids.empty() || !modified_playlist_ids.empty();
    }
};

class IScenarioRepository : public NonCopyable {
public:
    virtual ~IScenarioRepository() = default;

    virtual Status initialize(const std::filesystem::path& scenarios_dir,
                              const std::filesystem::path& playlists_dir) = 0;
    virtual Status reload_all() = 0;

    // Cross-platform non-blocking check for added/edited/removed JSON files.
    virtual HotReloadEvent poll_hot_reload() = 0;

    [[nodiscard]] virtual std::vector<ScenarioDefinition> list_scenarios() const = 0;
    [[nodiscard]] virtual Result<ScenarioDefinition> find_scenario(std::string_view id) const = 0;

    [[nodiscard]] virtual std::vector<PlaylistDefinition> list_playlists() const = 0;
    [[nodiscard]] virtual Result<PlaylistDefinition> find_playlist(std::string_view id) const = 0;

    [[nodiscard]] virtual Status
    validate_scenario_file(const std::filesystem::path& path) const = 0;
};

std::unique_ptr<IScenarioRepository> create_scenario_repository();

} // namespace aim
