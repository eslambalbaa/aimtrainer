#pragma once

#include "core/app_config.hpp"
#include "core/i_movement.hpp"
#include "core/i_platform.hpp"
#include "core/i_scenario.hpp"
#include "core/result.hpp"
#include "core/types.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace aim {

enum class RunPhase : std::uint8_t {
    Idle = 0,
    Countdown,
    Active,
    Paused,
    Completed,
};

struct SimEvent {
    enum class Type : std::uint8_t {
        CountdownTick = 0,
        RunStarted,
        ShotFired,
        TargetHit,
        TargetKilled,
        ShotMissed,
        TrackingTickHit,
        TrackingTickMiss,
        RunCompleted,
    };

    Type type = Type::ShotFired;
    TargetId target_id;
    math::vec3 world_pos{};
    float damage_dealt = 0.0f;
    float remaining_hp_fraction = 0.0f;
    std::int32_t countdown_value = 0;
};

struct TargetSnapshot {
    TargetId id;
    std::string archetype_id;
    Transform transform;
    HitShapeType shape = HitShapeType::Sphere;
    float radius = 0.35f;
    float half_height = 0.45f;
    bool headshot_only = false;
    float hp = 1.0f;
    float max_hp = 1.0f;
    math::vec4 color{0.15f, 0.85f, 0.95f, 1.0f};
    float hit_flash = 0.0f;
    MeshHandle mesh_override;
};

struct LiveMetrics {
    RunPhase phase = RunPhase::Idle;
    ScenarioMode mode = ScenarioMode::Clicking;
    float time_remaining_s = 0.0f;
    float time_elapsed_s = 0.0f;
    float countdown_remaining_s = 0.0f;
    double score = 0.0;
    std::uint32_t shots_fired = 0;
    std::uint32_t shots_hit = 0;
    std::uint32_t kills = 0;
    double tracking_time_on_target_s = 0.0;
    double tracking_total_time_s = 0.0;
    float average_ttk_ms = 0.0f;
    std::uint32_t current_streak = 0;
    std::uint32_t best_streak = 0;
    std::uint32_t ammo_in_magazine = 0;
    std::uint32_t magazine_capacity = 0;
    bool reloading = false;
    bool crosshair_on_target = false;

    [[nodiscard]] float accuracy_percent() const noexcept {
        if (mode == ScenarioMode::Tracking && tracking_total_time_s > 0.0) {
            return static_cast<float>((tracking_time_on_target_s / tracking_total_time_s) * 100.0);
        }
        return shots_fired > 0
                   ? (static_cast<float>(shots_hit) / static_cast<float>(shots_fired)) * 100.0f
                   : 0.0f;
    }

    [[nodiscard]] float time_on_target_percent() const noexcept {
        return tracking_total_time_s > 0.0
                   ? static_cast<float>((tracking_time_on_target_s / tracking_total_time_s) * 100.0)
                   : 0.0f;
    }

    [[nodiscard]] float kills_per_minute() const noexcept {
        return time_elapsed_s > math::kEpsilon
                   ? (static_cast<float>(kills) * 60.0f) / time_elapsed_s
                   : 0.0f;
    }
};

struct RunSummary {
    std::string scenario_id;
    std::string scenario_name;
    ScenarioMode mode = ScenarioMode::Clicking;
    std::uint64_t epoch_seconds = 0;
    double final_score = 0.0;
    float accuracy_percent = 0.0f;
    float time_on_target_percent = 0.0f;
    std::uint32_t shots_fired = 0;
    std::uint32_t shots_hit = 0;
    std::uint32_t kills = 0;
    float average_ttk_ms = 0.0f;
    float duration_seconds = 0.0f;
    float cm_per_360 = 0.0f;
    float fov_degrees = 0.0f;
    bool completed_full_duration = false;
};

class ISimulation : public NonCopyable {
public:
    virtual ~ISimulation() = default;

    virtual Status initialize(const IMovementRegistry& movement_registry) = 0;

    // Registers optional CPU triangle mesh data for HitShapeType::Mesh analytical raycasts,
    // keyed by TargetArchetype::mesh_asset so spawned targets bind both collision and visual mesh.
    virtual void register_collision_mesh(std::string_view asset_key, MeshHandle visual_mesh,
                                         CollisionMesh mesh) = 0;

    virtual Status load_scenario(const ScenarioDefinition& scenario, const AimConfig& aim_config,
                                 std::uint64_t rng_seed = 0) = 0;
    virtual void start_run() = 0;
    virtual void restart_run() = 0;
    virtual void set_paused(bool paused) = 0;
    virtual void abort_run() = 0;

    virtual void update_aim_config(const AimConfig& aim_config) = 0;
    virtual void set_viewport_aspect(float aspect_ratio) = 0;

    // Advances camera look (raw counts), target movement, hit detection, and scoring.
    virtual void step(const FrameTiming& timing, const InputSnapshot& input,
                      std::vector<SimEvent>& out_events) = 0;

    [[nodiscard]] virtual const CameraState& camera() const = 0;
    [[nodiscard]] virtual std::span<const TargetSnapshot> targets() const = 0;
    [[nodiscard]] virtual const LiveMetrics& metrics() const = 0;
    [[nodiscard]] virtual std::optional<RunSummary> last_run_summary() const = 0;
    [[nodiscard]] virtual const ScenarioDefinition* active_scenario() const = 0;
};

std::unique_ptr<ISimulation> create_simulation();

} // namespace aim
