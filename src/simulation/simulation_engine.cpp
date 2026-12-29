#include "core/i_simulation.hpp"

#include "hit_detection.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aim {
namespace {

inline constexpr float kHitFlashDecaySeconds = 0.12f;

float wrap_angle_pi(float rad) noexcept {
    float wrapped = std::fmod(rad + math::kPi, math::kTwoPi);
    if (wrapped < 0.0f) {
        wrapped += math::kTwoPi;
    }
    return wrapped - math::kPi;
}

std::uint64_t current_utc_epoch_seconds() noexcept {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto secs = std::chrono::duration_cast<std::chrono::seconds>(now).count();
    return secs > 0 ? static_cast<std::uint64_t>(secs) : 0u;
}

std::uint64_t generate_runtime_seed() noexcept {
    const auto ticks = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    std::uint64_t z = static_cast<std::uint64_t>(ticks) + 0x9e3779b97f4a7c15ull;
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31u);
}

math::vec3 apply_cone_spread(const math::vec3& forward, float spread_rad,
                             std::mt19937_64& rng) noexcept {
    if (spread_rad <= math::kEpsilon) {
        return forward;
    }
    std::uniform_real_distribution<float> dist_u(0.0f, 1.0f);
    const float angle = spread_rad * std::sqrt(dist_u(rng));
    const float azimuth = math::kTwoPi * dist_u(rng);

    const math::vec3 ref =
        std::fabs(forward.y) < 0.99f ? math::vec3{0.0f, 1.0f, 0.0f} : math::vec3{1.0f, 0.0f, 0.0f};
    const math::vec3 right = math::normalize(math::cross(forward, ref));
    const math::vec3 up = math::cross(right, forward);

    const float sin_a = std::sin(angle);
    const float cos_a = std::cos(angle);
    return math::normalize(forward * cos_a +
                           (right * std::cos(azimuth) + up * std::sin(azimuth)) * sin_a);
}

struct TargetEntity {
    TargetId id;
    std::size_t archetype_index = 0;
    std::string mesh_asset;
    TargetKinematics kinematics;
    std::unique_ptr<IMovementBehavior> movement;
    float hp = 1.0f;
    float max_hp = 1.0f;
    float hit_flash = 0.0f;
    float time_since_damaged_s = 0.0f;
    std::optional<double> first_damage_time_s;
    std::optional<std::size_t> spawn_slot;
};

class SimulationEngine final : public ISimulation {
public:
    Status initialize(const IMovementRegistry& movement_registry) override {
        movement_registry_ = &movement_registry;
        initialized_ = true;
        return Status::ok_status();
    }

    void register_collision_mesh(std::string_view asset_key, MeshHandle visual_mesh,
                                 CollisionMesh mesh) override {
        mesh_table_[std::string(asset_key)] = sim::RegisteredMesh{visual_mesh, std::move(mesh)};
    }

    static bool is_finite_vec3(const math::vec3& v) noexcept {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    Status load_scenario(const ScenarioDefinition& scenario, const AimConfig& aim_config,
                         std::uint64_t rng_seed) override {
        if (!initialized_ || movement_registry_ == nullptr) {
            return Status::error(ErrorCode::InternalError,
                                 "Simulation must be initialized before loading a scenario");
        }
        if (scenario.targets.empty()) {
            return Status::error(ErrorCode::ValidationFailed,
                                 "Scenario must define at least one target archetype");
        }
        if (!std::isfinite(scenario.duration_seconds) || scenario.duration_seconds <= 0.0f) {
            return Status::error(ErrorCode::ValidationFailed,
                                 "Scenario duration_seconds must be positive and finite");
        }
        if (!std::isfinite(scenario.countdown_seconds) || scenario.countdown_seconds < 0.0f) {
            return Status::error(ErrorCode::ValidationFailed,
                                 "Scenario countdown_seconds must be non-negative and finite");
        }
        if (!std::isfinite(scenario.weapon.fire_rate_hz) || scenario.weapon.fire_rate_hz <= 0.0f ||
            !std::isfinite(scenario.weapon.damage_per_hit) ||
            scenario.weapon.damage_per_hit <= 0.0f || !std::isfinite(scenario.weapon.spread_rad) ||
            scenario.weapon.spread_rad < 0.0f || !std::isfinite(scenario.weapon.reload_time_s) ||
            scenario.weapon.reload_time_s < 0.0f) {
            return Status::error(ErrorCode::ValidationFailed,
                                 "Scenario weapon parameters must be valid finite values");
        }
        if (!is_finite_vec3(scenario.arena.player_spawn) ||
            !is_finite_vec3(scenario.arena.room_half_extents) ||
            scenario.arena.room_half_extents.x <= 0.0f ||
            scenario.arena.room_half_extents.y <= 0.0f ||
            scenario.arena.room_half_extents.z <= 0.0f ||
            !std::isfinite(scenario.arena.player_initial_yaw_deg) ||
            !std::isfinite(scenario.arena.player_initial_pitch_deg)) {
            return Status::error(ErrorCode::ValidationFailed,
                                 "Scenario arena parameters must be finite and valid");
        }
        if (!is_finite_vec3(scenario.spawn.volume.min) ||
            !is_finite_vec3(scenario.spawn.volume.max) || !scenario.spawn.volume.valid() ||
            !std::isfinite(scenario.spawn.grid_spacing) || scenario.spawn.grid_spacing <= 0.0f ||
            !std::isfinite(scenario.spawn.min_target_separation) ||
            scenario.spawn.min_target_separation < 0.0f ||
            !std::isfinite(scenario.spawn.respawn_delay_s) ||
            scenario.spawn.respawn_delay_s < 0.0f) {
            return Status::error(ErrorCode::ValidationFailed,
                                 "Scenario spawn parameters must be finite and valid");
        }
        for (const math::vec3& pt : scenario.spawn.fixed_points) {
            if (!is_finite_vec3(pt)) {
                return Status::error(ErrorCode::ValidationFailed,
                                     "Scenario fixed_points must contain finite coordinates");
            }
        }
        for (const TargetArchetype& arch : scenario.targets) {
            if (!std::isfinite(arch.radius) || arch.radius <= 0.0f || !std::isfinite(arch.max_hp) ||
                arch.max_hp <= 0.0f || !std::isfinite(arch.half_height) ||
                arch.half_height < 0.0f || !std::isfinite(arch.hp_regen_per_sec) ||
                arch.hp_regen_per_sec < 0.0f || !std::isfinite(arch.regen_delay_s) ||
                arch.regen_delay_s < 0.0f || !std::isfinite(arch.spawn_weight) ||
                arch.spawn_weight <= 0.0f) {
                return Status::error(ErrorCode::ValidationFailed,
                                     "Target archetype parameters must be valid finite values");
            }
            const MovementParams& mv = arch.movement;
            if (mv.type.empty() || !movement_registry_->has(mv.type)) {
                return Status::error(ErrorCode::ValidationFailed,
                                     "Unknown movement behavior type '" + mv.type + "'");
            }
            if (!std::isfinite(mv.speed_min) || mv.speed_min < 0.0f ||
                !std::isfinite(mv.speed_max) || mv.speed_max < 0.0f ||
                !std::isfinite(mv.acceleration) || mv.acceleration < 0.0f ||
                !std::isfinite(mv.direction_change_min_s) || mv.direction_change_min_s < 0.0f ||
                !std::isfinite(mv.direction_change_max_s) || mv.direction_change_max_s < 0.0f ||
                !std::isfinite(mv.amplitude) || mv.amplitude < 0.0f ||
                !std::isfinite(mv.frequency_hz) || mv.frequency_hz < 0.0f ||
                !std::isfinite(mv.gravity) || mv.gravity < 0.0f || !std::isfinite(mv.restitution) ||
                mv.restitution < 0.0f || !std::isfinite(mv.orbit_radius) ||
                mv.orbit_radius < 0.0f || !std::isfinite(mv.vertical_amplitude) ||
                mv.vertical_amplitude < 0.0f) {
                return Status::error(ErrorCode::ValidationFailed,
                                     "Target movement parameters must be non-negative finite");
            }
        }

        scenario_ = scenario;
        aim_config_ = aim_config;
        base_seed_ = rng_seed;
        reset_internal_state(RunPhase::Idle);
        return Status::ok_status();
    }

    void start_run() override {
        if (!scenario_.has_value()) {
            return;
        }
        const RunPhase initial =
            scenario_->countdown_seconds > 0.0f ? RunPhase::Countdown : RunPhase::Active;
        reset_internal_state(initial);
        pending_start_event_ = (initial == RunPhase::Active);
    }

    void restart_run() override { start_run(); }

    void set_paused(bool paused) override {
        if (paused) {
            if (metrics_.phase == RunPhase::Active || metrics_.phase == RunPhase::Countdown) {
                phase_before_pause_ = metrics_.phase;
                metrics_.phase = RunPhase::Paused;
            }
        } else if (metrics_.phase == RunPhase::Paused) {
            metrics_.phase = phase_before_pause_;
        }
    }

    void abort_run() override {
        if (!scenario_.has_value()) {
            return;
        }
        const bool was_active =
            metrics_.phase == RunPhase::Active ||
            (metrics_.phase == RunPhase::Paused && phase_before_pause_ == RunPhase::Active);
        if (was_active) {
            last_run_summary_ = build_run_summary(false);
        }
        reset_internal_state(RunPhase::Idle);
    }

    void update_aim_config(const AimConfig& aim_config) override {
        aim_config_ = aim_config;
        update_camera_fov();
    }

    void set_viewport_aspect(float aspect_ratio) override {
        if (std::isfinite(aspect_ratio) && aspect_ratio > math::kEpsilon) {
            camera_.aspect_ratio = aspect_ratio;
            update_camera_fov();
        }
    }

    void step(const FrameTiming& timing, const InputSnapshot& input,
              std::vector<SimEvent>& out_events) override {
        out_events.clear();
        if (!scenario_.has_value()) {
            return;
        }

        if (metrics_.phase == RunPhase::Idle || metrics_.phase == RunPhase::Paused ||
            metrics_.phase == RunPhase::Completed) {
            return;
        }

        const float dt = std::isfinite(timing.dt_seconds)
                             ? static_cast<float>(std::clamp(timing.dt_seconds, 0.0, 0.1))
                             : 0.0f;
        apply_camera_look(input);

        if (metrics_.phase == RunPhase::Countdown) {
            advance_countdown(dt, out_events);
            sync_snapshots();
            update_crosshair_hover();
            return;
        }

        if (pending_start_event_) {
            pending_start_event_ = false;
            SimEvent ev;
            ev.type = SimEvent::Type::RunStarted;
            out_events.push_back(ev);
        }

        advance_active_simulation(dt, input, out_events);
    }

    [[nodiscard]] const CameraState& camera() const override { return camera_; }

    [[nodiscard]] std::span<const TargetSnapshot> targets() const override { return snapshots_; }

    [[nodiscard]] const LiveMetrics& metrics() const override { return metrics_; }

    [[nodiscard]] std::optional<RunSummary> last_run_summary() const override {
        return last_run_summary_;
    }

    [[nodiscard]] const ScenarioDefinition* active_scenario() const override {
        return scenario_.has_value() ? &(*scenario_) : nullptr;
    }

private:
    void update_camera_fov() noexcept {
        camera_.vertical_fov_rad = compute_vertical_fov_rad(
            aim_config_.fov_degrees, aim_config_.fov_mode, camera_.aspect_ratio);
    }

    void reset_camera() noexcept {
        if (!scenario_.has_value()) {
            return;
        }
        camera_.position = scenario_->arena.player_spawn;
        camera_.yaw_rad = wrap_angle_pi(math::radians(scenario_->arena.player_initial_yaw_deg));
        camera_.pitch_rad = math::clamp(math::radians(scenario_->arena.player_initial_pitch_deg),
                                        -kMaxPitchRad, kMaxPitchRad);
        update_camera_fov();
    }

    void reset_internal_state(RunPhase phase) {
        const std::uint64_t effective_seed =
            base_seed_ != 0u ? base_seed_ : generate_runtime_seed();
        rng_.seed(effective_seed);

        entities_.clear();
        snapshots_.clear();
        snapshot_mesh_keys_.clear();
        pending_respawns_.clear();
        next_target_id_ = 1;
        last_killed_slot_.reset();

        metrics_ = LiveMetrics{};
        metrics_.phase = phase;
        metrics_.mode = scenario_->mode;
        metrics_.time_remaining_s = scenario_->duration_seconds;
        metrics_.countdown_remaining_s =
            phase == RunPhase::Countdown ? scenario_->countdown_seconds : 0.0f;
        metrics_.magazine_capacity = scenario_->weapon.magazine_size;
        metrics_.ammo_in_magazine = scenario_->weapon.magazine_size;
        metrics_.reloading = false;

        last_countdown_int_ =
            static_cast<std::int32_t>(std::ceil(metrics_.countdown_remaining_s)) + 1;
        phase_before_pause_ = phase;
        pending_start_event_ = false;
        fire_cooldown_s_ = 0.0f;
        tracking_tick_accum_s_ = 0.0f;
        reload_timer_s_ = 0.0f;
        total_ttk_ms_ = 0.0;
        ttk_kills_ = 0;

        reset_camera();
        build_grid_slots();

        const std::uint32_t initial_count =
            std::clamp(scenario_->spawn.simultaneous_targets, 1u, 256u);
        for (std::uint32_t i = 0; i < initial_count; ++i) {
            spawn_one_target();
        }
        sync_snapshots();
        update_crosshair_hover();
    }

    void apply_camera_look(const InputSnapshot& input) noexcept {
        if (!std::isfinite(input.mouse_dx) || !std::isfinite(input.mouse_dy)) {
            return;
        }
        const float rad_per_count =
            radians_per_mouse_count(aim_config_.cm_per_360, aim_config_.mouse_dpi);
        if (rad_per_count <= 0.0f) {
            return;
        }
        // Positive mouse_dx turns clockwise around +Y (decreasing yaw turns -Z toward +X).
        camera_.yaw_rad = wrap_angle_pi(camera_.yaw_rad - input.mouse_dx * rad_per_count);
        // Screen-space mouse_dy is negative when moving up; standard FPS increases pitch on up.
        const float y_sign = aim_config_.invert_y ? 1.0f : -1.0f;
        camera_.pitch_rad = math::clamp(camera_.pitch_rad + input.mouse_dy * rad_per_count * y_sign,
                                        -kMaxPitchRad, kMaxPitchRad);
    }

    void advance_countdown(float dt, std::vector<SimEvent>& out_events) {
        metrics_.countdown_remaining_s = std::max(0.0f, metrics_.countdown_remaining_s - dt);
        const auto current_int =
            static_cast<std::int32_t>(std::ceil(metrics_.countdown_remaining_s));
        if (current_int > 0 && current_int < last_countdown_int_) {
            last_countdown_int_ = current_int;
            SimEvent ev;
            ev.type = SimEvent::Type::CountdownTick;
            ev.countdown_value = current_int;
            out_events.push_back(ev);
        }

        if (metrics_.countdown_remaining_s <= 0.0f) {
            metrics_.phase = RunPhase::Active;
            SimEvent ev;
            ev.type = SimEvent::Type::RunStarted;
            out_events.push_back(ev);
        }
    }

    void apply_player_movement(float dt, const InputSnapshot& input) noexcept {
        if (!scenario_.has_value() || !scenario_->arena.allow_player_movement || dt <= 0.0f) {
            return;
        }
        math::vec3 move_dir{0.0f, 0.0f, 0.0f};
        math::vec3 flat_fwd = camera_.forward();
        flat_fwd.y = 0.0f;
        flat_fwd = math::safe_normalize(flat_fwd, {0.0f, 0.0f, -1.0f});
        const math::vec3 flat_right = camera_.right();

        if (input.is_key_down(Key::W)) {
            move_dir += flat_fwd;
        }
        if (input.is_key_down(Key::S)) {
            move_dir -= flat_fwd;
        }
        if (input.is_key_down(Key::D)) {
            move_dir += flat_right;
        }
        if (input.is_key_down(Key::A)) {
            move_dir -= flat_right;
        }
        const float len = math::length(move_dir);
        if (len > math::kEpsilon) {
            constexpr float kPlayerMoveSpeedMps = 4.8f;
            constexpr float kWallMargin = 0.75f;
            camera_.position += (move_dir / len) * (kPlayerMoveSpeedMps * dt);
            const float max_x = std::max(0.5f, scenario_->arena.room_half_extents.x - kWallMargin);
            const float max_z = std::max(0.5f, scenario_->arena.room_half_extents.z - kWallMargin);
            camera_.position.x = math::clamp(camera_.position.x, -max_x, max_x);
            camera_.position.z = math::clamp(camera_.position.z, -max_z, max_z);
        }
    }

    void advance_active_simulation(float dt, const InputSnapshot& input,
                                   std::vector<SimEvent>& out_events) {
        const float remaining_duration =
            std::max(0.0f, scenario_->duration_seconds - metrics_.time_elapsed_s);
        const float step_dt = std::min(dt, remaining_duration);

        apply_player_movement(step_dt, input);
        const MovementBounds bounds{scenario_->spawn.volume, camera_.position};

        for (TargetEntity& entity : entities_) {
            const TargetArchetype& arch = scenario_->targets[entity.archetype_index];
            if (entity.movement != nullptr) {
                entity.movement->update(entity.kinematics, step_dt, arch.movement, bounds);
            } else {
                entity.kinematics.age_seconds += step_dt;
            }
            if (entity.hit_flash > 0.0f) {
                entity.hit_flash =
                    std::max(0.0f, entity.hit_flash - step_dt / kHitFlashDecaySeconds);
            }
            entity.time_since_damaged_s += step_dt;
            if (arch.hp_regen_per_sec > 0.0f && entity.hp < entity.max_hp &&
                entity.time_since_damaged_s >= arch.regen_delay_s) {
                entity.hp = std::min(entity.max_hp, entity.hp + arch.hp_regen_per_sec * step_dt);
                if (entity.hp >= entity.max_hp) {
                    entity.first_damage_time_s.reset();
                }
            }
        }

        process_pending_respawns(step_dt);
        sync_snapshots();
        update_crosshair_hover();

        process_reload(step_dt, input);
        fire_cooldown_s_ = std::max(-step_dt, fire_cooldown_s_ - step_dt);

        if (scenario_->mode == ScenarioMode::Tracking) {
            process_tracking_step(step_dt, input, out_events);
        } else {
            process_weapon_fire(input, out_events);
        }

        update_score();
        sync_snapshots();
        update_crosshair_hover();

        metrics_.time_elapsed_s += step_dt;
        if (metrics_.time_elapsed_s >= scenario_->duration_seconds - 1.0e-6f) {
            metrics_.time_elapsed_s = scenario_->duration_seconds;
            metrics_.time_remaining_s = 0.0f;
            metrics_.phase = RunPhase::Completed;
            update_score();
            last_run_summary_ = build_run_summary(true);
            SimEvent ev;
            ev.type = SimEvent::Type::RunCompleted;
            out_events.push_back(ev);
        } else {
            metrics_.time_remaining_s =
                std::max(0.0f, scenario_->duration_seconds - metrics_.time_elapsed_s);
        }
    }

    void process_reload(float dt, const InputSnapshot& input) noexcept {
        const WeaponProfile& weapon = scenario_->weapon;
        if (weapon.magazine_size == 0u) {
            return;
        }
        if (metrics_.reloading) {
            reload_timer_s_ -= dt;
            if (reload_timer_s_ <= 0.0f) {
                metrics_.reloading = false;
                metrics_.ammo_in_magazine = weapon.magazine_size;
                reload_timer_s_ = 0.0f;
            }
            return;
        }
        if (input.was_key_pressed(Key::R) && metrics_.ammo_in_magazine < weapon.magazine_size) {
            start_reload();
        }
    }

    void start_reload() noexcept {
        const WeaponProfile& weapon = scenario_->weapon;
        if (weapon.magazine_size == 0u) {
            return;
        }
        if (weapon.reload_time_s <= math::kEpsilon) {
            metrics_.ammo_in_magazine = weapon.magazine_size;
            metrics_.reloading = false;
            return;
        }
        metrics_.reloading = true;
        reload_timer_s_ = weapon.reload_time_s;
    }

    void process_tracking_step(float dt, const InputSnapshot& input,
                               std::vector<SimEvent>& out_events) {
        if (dt <= 0.0f) {
            return;
        }
        // Total active tracking time always advances so players cannot game ToT% by releasing fire.
        metrics_.tracking_total_time_s += static_cast<double>(dt);

        const WeaponProfile& weapon = scenario_->weapon;
        const bool engaged = weapon.continuous_beam || input.is_mouse_down(MouseButton::Left);
        if (!engaged || metrics_.reloading) {
            tracking_tick_accum_s_ = 0.0f;
            return;
        }

        const auto hover_hit =
            sim::raycast_targets(camera_.aim_ray(), snapshots_, snapshot_mesh_keys_, mesh_table_);
        if (hover_hit.has_value()) {
            metrics_.tracking_time_on_target_s += static_cast<double>(dt);
        }

        const float safe_fire_rate = std::isfinite(weapon.fire_rate_hz)
                                         ? std::clamp(weapon.fire_rate_hz, 0.1f, 200.0f)
                                         : 10.0f;
        const float tick_interval = 1.0f / safe_fire_rate;
        tracking_tick_accum_s_ += dt;
        int tick_budget = 64;
        while (tracking_tick_accum_s_ >= tick_interval && tick_budget-- > 0) {
            tracking_tick_accum_s_ -= tick_interval;
            if (weapon.magazine_size > 0u) {
                if (metrics_.ammo_in_magazine == 0u) {
                    start_reload();
                    break;
                }
                --metrics_.ammo_in_magazine;
            }

            ++metrics_.shots_fired;
            SimEvent shot_ev;
            shot_ev.type = SimEvent::Type::ShotFired;
            out_events.push_back(shot_ev);

            const math::Ray ray{
                camera_.position,
                apply_cone_spread(camera_.forward(), weapon.spread_rad, rng_),
            };
            const auto hit =
                sim::raycast_targets(ray, snapshots_, snapshot_mesh_keys_, mesh_table_);
            if (hit.has_value()) {
                ++metrics_.shots_hit;
                ++metrics_.current_streak;
                metrics_.best_streak = std::max(metrics_.best_streak, metrics_.current_streak);

                apply_damage_to_target(hit->index, hit->world_pos, weapon.damage_per_hit,
                                       SimEvent::Type::TrackingTickHit, out_events);
                sync_snapshots();
            } else {
                metrics_.current_streak = 0;
                SimEvent miss_ev;
                miss_ev.type = SimEvent::Type::TrackingTickMiss;
                out_events.push_back(miss_ev);
            }

            if (weapon.magazine_size > 0u && metrics_.ammo_in_magazine == 0u) {
                start_reload();
                break;
            }
        }
    }

    void process_weapon_fire(const InputSnapshot& input, std::vector<SimEvent>& out_events) {
        const WeaponProfile& weapon = scenario_->weapon;
        const bool auto_fire = weapon.automatic || scenario_->mode == ScenarioMode::Switching;
        const bool trigger = auto_fire ? input.is_mouse_down(MouseButton::Left)
                                       : input.was_mouse_pressed(MouseButton::Left);
        if (!trigger) {
            fire_cooldown_s_ = std::max(0.0f, fire_cooldown_s_);
            return;
        }
        if (metrics_.reloading || fire_cooldown_s_ > 0.0f) {
            return;
        }

        const float shot_interval = 1.0f / std::max(weapon.fire_rate_hz, 0.1f);
        int shot_budget = auto_fire ? 8 : 1;
        while (fire_cooldown_s_ <= 0.0f && shot_budget-- > 0) {
            if (weapon.magazine_size > 0u) {
                if (metrics_.ammo_in_magazine == 0u) {
                    start_reload();
                    return;
                }
                --metrics_.ammo_in_magazine;
            }

            // Preserve sub-frame cooldown carry-over for auto fire so DPS is frame-rate invariant.
            fire_cooldown_s_ = auto_fire ? (fire_cooldown_s_ + shot_interval) : shot_interval;
            ++metrics_.shots_fired;

            SimEvent shot_ev;
            shot_ev.type = SimEvent::Type::ShotFired;
            out_events.push_back(shot_ev);

            const math::Ray ray{
                camera_.position,
                apply_cone_spread(camera_.forward(), weapon.spread_rad, rng_),
            };
            const auto hit =
                sim::raycast_targets(ray, snapshots_, snapshot_mesh_keys_, mesh_table_);
            if (hit.has_value()) {
                ++metrics_.shots_hit;
                ++metrics_.current_streak;
                metrics_.best_streak = std::max(metrics_.best_streak, metrics_.current_streak);
                apply_damage_to_target(hit->index, hit->world_pos, weapon.damage_per_hit,
                                       SimEvent::Type::TargetHit, out_events);
                sync_snapshots();
            } else {
                metrics_.current_streak = 0;
                SimEvent miss_ev;
                miss_ev.type = SimEvent::Type::ShotMissed;
                out_events.push_back(miss_ev);
            }

            if (weapon.magazine_size > 0u && metrics_.ammo_in_magazine == 0u) {
                start_reload();
                return;
            }
            if (!auto_fire) {
                break;
            }
        }
    }

    void apply_damage_to_target(std::size_t entity_index, const math::vec3& world_pos, float damage,
                                SimEvent::Type hit_event_type, std::vector<SimEvent>& out_events) {
        TargetEntity& target = entities_[entity_index];
        if (!target.first_damage_time_s.has_value()) {
            target.first_damage_time_s = static_cast<double>(metrics_.time_elapsed_s);
        }
        target.time_since_damaged_s = 0.0f;
        target.hit_flash = 1.0f;
        target.hp = std::max(0.0f, target.hp - damage);

        const float hp_frac = target.max_hp > math::kEpsilon ? (target.hp / target.max_hp) : 0.0f;
        SimEvent hit_ev;
        hit_ev.type = hit_event_type;
        hit_ev.target_id = target.id;
        hit_ev.world_pos = world_pos;
        hit_ev.damage_dealt = damage;
        hit_ev.remaining_hp_fraction = hp_frac;
        out_events.push_back(hit_ev);

        if (target.hp <= 0.0f) {
            ++metrics_.kills;
            if (target.first_damage_time_s.has_value()) {
                const double ttk_ms = std::max(0.0, (static_cast<double>(metrics_.time_elapsed_s) -
                                                     *target.first_damage_time_s) *
                                                        1000.0);
                total_ttk_ms_ += ttk_ms;
                ++ttk_kills_;
                metrics_.average_ttk_ms =
                    static_cast<float>(total_ttk_ms_ / static_cast<double>(ttk_kills_));
            }

            SimEvent kill_ev;
            kill_ev.type = SimEvent::Type::TargetKilled;
            kill_ev.target_id = target.id;
            kill_ev.world_pos = world_pos;
            kill_ev.damage_dealt = damage;
            kill_ev.remaining_hp_fraction = 0.0f;
            out_events.push_back(kill_ev);

            last_killed_slot_ = target.spawn_slot;
            entities_.erase(entities_.begin() + static_cast<std::ptrdiff_t>(entity_index));

            if (scenario_->spawn.respawn_delay_s <= math::kEpsilon) {
                spawn_one_target();
            } else {
                pending_respawns_.push_back(scenario_->spawn.respawn_delay_s);
            }
        }
    }

    void process_pending_respawns(float dt) {
        std::size_t write = 0;
        for (std::size_t i = 0; i < pending_respawns_.size(); ++i) {
            const float remaining = pending_respawns_[i] - dt;
            if (remaining <= 0.0f) {
                spawn_one_target();
            } else {
                pending_respawns_[write++] = remaining;
            }
        }
        pending_respawns_.resize(write);
    }

    void update_score() noexcept {
        const ScoringRule& rule = scenario_->scoring;
        double raw = 0.0;
        if (scenario_->mode == ScenarioMode::Tracking) {
            raw = metrics_.tracking_time_on_target_s *
                      static_cast<double>(rule.points_per_second_on_target) +
                  static_cast<double>(metrics_.kills) * static_cast<double>(rule.points_per_kill);
        } else {
            const std::uint32_t misses = metrics_.shots_fired >= metrics_.shots_hit
                                             ? (metrics_.shots_fired - metrics_.shots_hit)
                                             : 0u;
            raw =
                static_cast<double>(metrics_.shots_hit) * static_cast<double>(rule.points_per_hit) +
                static_cast<double>(metrics_.kills) * static_cast<double>(rule.points_per_kill) +
                static_cast<double>(misses) * static_cast<double>(rule.points_per_miss);
        }

        if (rule.multiply_by_accuracy) {
            const double acc_ratio =
                std::clamp(static_cast<double>(metrics_.accuracy_percent()) / 100.0, 0.0, 1.0);
            raw *= acc_ratio;
        }
        metrics_.score = std::max(0.0, raw);
    }

    void update_crosshair_hover() noexcept {
        const auto hit =
            sim::raycast_targets(camera_.aim_ray(), snapshots_, snapshot_mesh_keys_, mesh_table_);
        metrics_.crosshair_on_target = hit.has_value();
    }

    void sync_snapshots() {
        snapshots_.resize(entities_.size());
        snapshot_mesh_keys_.resize(entities_.size());

        for (std::size_t i = 0; i < entities_.size(); ++i) {
            const TargetEntity& e = entities_[i];
            const TargetArchetype& arch = scenario_->targets[e.archetype_index];

            TargetSnapshot snap;
            snap.id = e.id;
            snap.archetype_id = arch.id;
            snap.transform.position = e.kinematics.position;
            snap.transform.rotation = e.kinematics.rotation;
            if (arch.shape == HitShapeType::Mesh) {
                snap.transform.scale = {arch.radius, arch.radius, arch.radius};
            } else {
                snap.transform.scale = {1.0f, 1.0f, 1.0f};
            }
            snap.shape = arch.shape;
            snap.radius = arch.radius;
            snap.half_height = arch.half_height;
            snap.headshot_only = arch.headshot_only;
            snap.hp = e.hp;
            snap.max_hp = e.max_hp;
            snap.color = arch.color;
            snap.hit_flash = e.hit_flash;
            if (!e.mesh_asset.empty()) {
                if (const auto it = mesh_table_.find(e.mesh_asset); it != mesh_table_.end()) {
                    snap.mesh_override = it->second.visual_mesh;
                }
            }

            snapshots_[i] = std::move(snap);
            snapshot_mesh_keys_[i] = e.mesh_asset;
        }
    }

    void build_grid_slots() {
        grid_slots_.clear();
        const SpawnRule& spawn = scenario_->spawn;
        const std::uint32_t cols = std::clamp(spawn.grid_cols, 1u, 64u);
        const std::uint32_t rows = std::clamp(spawn.grid_rows, 1u, 64u);
        const math::vec3 center = spawn.volume.center();
        const float half_w = static_cast<float>(cols - 1u) * spawn.grid_spacing * 0.5f;
        const float half_h = static_cast<float>(rows - 1u) * spawn.grid_spacing * 0.5f;

        grid_slots_.reserve(static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows));
        for (std::uint32_t r = 0; r < rows; ++r) {
            for (std::uint32_t c = 0; c < cols; ++c) {
                grid_slots_.push_back({
                    center.x - half_w + static_cast<float>(c) * spawn.grid_spacing,
                    center.y - half_h + static_cast<float>(r) * spawn.grid_spacing,
                    center.z,
                });
            }
        }
    }

    std::size_t pick_archetype_index() {
        float total_weight = 0.0f;
        for (const TargetArchetype& t : scenario_->targets) {
            total_weight += std::max(0.0f, t.spawn_weight);
        }
        if (total_weight <= math::kEpsilon) {
            return 0;
        }
        std::uniform_real_distribution<float> dist(0.0f, total_weight);
        float sample = dist(rng_);
        for (std::size_t i = 0; i < scenario_->targets.size(); ++i) {
            sample -= std::max(0.0f, scenario_->targets[i].spawn_weight);
            if (sample <= 0.0f) {
                return i;
            }
        }
        return scenario_->targets.size() - 1;
    }

    bool satisfies_separation(const math::vec3& pos, float min_sep) const noexcept {
        if (min_sep <= math::kEpsilon) {
            return true;
        }
        const float min_sep_sq = min_sep * min_sep;
        for (const TargetEntity& e : entities_) {
            if (math::distance_sq(e.kinematics.position, pos) < min_sep_sq) {
                return false;
            }
        }
        return true;
    }

    float min_distance_to_existing(const math::vec3& pos) const noexcept {
        float best = std::numeric_limits<float>::max();
        for (const TargetEntity& e : entities_) {
            best = std::min(best, math::distance(e.kinematics.position, pos));
        }
        return best;
    }

    std::pair<math::vec3, std::optional<std::size_t>> pick_spawn_position() {
        const SpawnRule& spawn = scenario_->spawn;

        if (spawn.pattern == "grid" && !grid_slots_.empty()) {
            const auto slot_occupied = [this](std::size_t slot_idx) {
                return std::any_of(
                    entities_.begin(), entities_.end(),
                    [slot_idx](const TargetEntity& e) { return e.spawn_slot == slot_idx; });
            };
            std::vector<std::size_t> free_slots;
            for (std::size_t i = 0; i < grid_slots_.size(); ++i) {
                if (!slot_occupied(i) && last_killed_slot_ != i) {
                    free_slots.push_back(i);
                }
            }
            if (free_slots.empty() && last_killed_slot_.has_value() &&
                *last_killed_slot_ < grid_slots_.size() && !slot_occupied(*last_killed_slot_)) {
                free_slots.push_back(*last_killed_slot_);
            }
            if (!free_slots.empty()) {
                std::uniform_int_distribution<std::size_t> dist(0, free_slots.size() - 1);
                const std::size_t slot = free_slots[dist(rng_)];
                return {grid_slots_[slot], slot};
            }
            // All grid slots are already occupied: stay on the grid instead of escaping to random.
            std::uniform_int_distribution<std::size_t> dist(0, grid_slots_.size() - 1);
            const std::size_t slot = dist(rng_);
            return {grid_slots_[slot], slot};
        }

        if (spawn.pattern == "fixed_points" && !spawn.fixed_points.empty()) {
            std::vector<std::size_t> free_pts;
            for (std::size_t i = 0; i < spawn.fixed_points.size(); ++i) {
                const bool occupied =
                    std::any_of(entities_.begin(), entities_.end(),
                                [i](const TargetEntity& e) { return e.spawn_slot == i; });
                if (!occupied) {
                    free_pts.push_back(i);
                }
            }
            if (!free_pts.empty()) {
                std::uniform_int_distribution<std::size_t> dist(0, free_pts.size() - 1);
                const std::size_t slot = free_pts[dist(rng_)];
                return {spawn.fixed_points[slot], slot};
            }
            std::uniform_int_distribution<std::size_t> dist(0, spawn.fixed_points.size() - 1);
            const std::size_t slot = dist(rng_);
            return {spawn.fixed_points[slot], slot};
        }

        if (spawn.pattern == "arc") {
            const math::vec3 origin = scenario_->arena.player_spawn;
            const math::vec3 vol_center = spawn.volume.center();
            const float radius = std::max(
                1.0f, math::length(math::vec2{vol_center.x - origin.x, vol_center.z - origin.z}));
            const float base_angle = std::atan2(vol_center.x - origin.x, origin.z - vol_center.z);
            const float half_arc =
                std::clamp(spawn.volume.extents().x / radius, 0.15f, math::kHalfPi);
            const float y_lo = std::min(spawn.volume.min.y, spawn.volume.max.y);
            const float y_hi = std::max(spawn.volume.min.y, spawn.volume.max.y);
            std::uniform_real_distribution<float> dist_a(base_angle - half_arc,
                                                         base_angle + half_arc);
            std::uniform_real_distribution<float> dist_y(y_lo, y_hi);

            math::vec3 best_pos = vol_center;
            float best_clearance = -1.0f;
            for (int attempt = 0; attempt < 32; ++attempt) {
                const float a = dist_a(rng_);
                const math::vec3 candidate{origin.x + std::sin(a) * radius, dist_y(rng_),
                                           origin.z - std::cos(a) * radius};
                if (satisfies_separation(candidate, spawn.min_target_separation)) {
                    return {candidate, std::nullopt};
                }
                const float clearance = min_distance_to_existing(candidate);
                if (clearance > best_clearance) {
                    best_clearance = clearance;
                    best_pos = candidate;
                }
            }
            return {best_pos, std::nullopt};
        }

        const float x_lo = std::min(spawn.volume.min.x, spawn.volume.max.x);
        const float x_hi = std::max(spawn.volume.min.x, spawn.volume.max.x);
        const float y_lo = std::min(spawn.volume.min.y, spawn.volume.max.y);
        const float y_hi = std::max(spawn.volume.min.y, spawn.volume.max.y);
        const float z_lo = std::min(spawn.volume.min.z, spawn.volume.max.z);
        const float z_hi = std::max(spawn.volume.min.z, spawn.volume.max.z);
        std::uniform_real_distribution<float> dist_x(x_lo, x_hi);
        std::uniform_real_distribution<float> dist_y(y_lo, y_hi);
        std::uniform_real_distribution<float> dist_z(z_lo, z_hi);

        math::vec3 best_pos = spawn.volume.center();
        float best_clearance = -1.0f;
        for (int attempt = 0; attempt < 32; ++attempt) {
            const math::vec3 candidate{dist_x(rng_), dist_y(rng_), dist_z(rng_)};
            if (satisfies_separation(candidate, spawn.min_target_separation)) {
                return {candidate, std::nullopt};
            }
            const float clearance = min_distance_to_existing(candidate);
            if (clearance > best_clearance) {
                best_clearance = clearance;
                best_pos = candidate;
            }
        }
        return {best_pos, std::nullopt};
    }

    void spawn_one_target() {
        const std::size_t arch_idx = pick_archetype_index();
        const TargetArchetype& arch = scenario_->targets[arch_idx];
        const auto [spawn_pos, slot] = pick_spawn_position();

        TargetEntity entity;
        entity.id = TargetId{next_target_id_++};
        entity.archetype_index = arch_idx;
        entity.mesh_asset = arch.mesh_asset;
        entity.kinematics.position = spawn_pos;
        entity.kinematics.velocity = {0.0f, 0.0f, 0.0f};
        entity.kinematics.rotation = math::quat::identity();
        entity.kinematics.age_seconds = 0.0f;
        entity.hp = arch.max_hp;
        entity.max_hp = arch.max_hp;
        entity.spawn_slot = slot;

        if (movement_registry_ != nullptr) {
            auto created = movement_registry_->create(arch.movement.type);
            if (created.ok()) {
                entity.movement = std::move(created).value();
                const MovementBounds bounds{scenario_->spawn.volume, camera_.position};
                entity.movement->reset(entity.kinematics, arch.movement, bounds, rng_());
            }
        }

        entities_.push_back(std::move(entity));
    }

    RunSummary build_run_summary(bool completed_full) const {
        RunSummary summary;
        summary.scenario_id = scenario_->id;
        summary.scenario_name = scenario_->name;
        summary.mode = scenario_->mode;
        summary.epoch_seconds = current_utc_epoch_seconds();
        summary.final_score = metrics_.score;
        summary.accuracy_percent = metrics_.accuracy_percent();
        summary.time_on_target_percent = metrics_.time_on_target_percent();
        summary.shots_fired = metrics_.shots_fired;
        summary.shots_hit = metrics_.shots_hit;
        summary.kills = metrics_.kills;
        summary.average_ttk_ms = metrics_.average_ttk_ms;
        summary.duration_seconds = metrics_.time_elapsed_s;
        summary.cm_per_360 = aim_config_.cm_per_360;
        summary.fov_degrees = aim_config_.fov_degrees;
        summary.completed_full_duration = completed_full;
        return summary;
    }

    const IMovementRegistry* movement_registry_ = nullptr;
    bool initialized_ = false;
    std::optional<ScenarioDefinition> scenario_;
    AimConfig aim_config_;
    std::uint64_t base_seed_ = 0;
    std::mt19937_64 rng_{};

    CameraState camera_;
    LiveMetrics metrics_;
    std::optional<RunSummary> last_run_summary_;
    RunPhase phase_before_pause_ = RunPhase::Idle;
    bool pending_start_event_ = false;
    std::int32_t last_countdown_int_ = 0;

    float fire_cooldown_s_ = 0.0f;
    float tracking_tick_accum_s_ = 0.0f;
    float reload_timer_s_ = 0.0f;
    double total_ttk_ms_ = 0.0;
    std::uint32_t ttk_kills_ = 0;

    std::uint32_t next_target_id_ = 1;
    std::vector<math::vec3> grid_slots_;
    std::optional<std::size_t> last_killed_slot_;
    std::vector<float> pending_respawns_;

    std::vector<TargetEntity> entities_;
    std::vector<TargetSnapshot> snapshots_;
    std::vector<std::string> snapshot_mesh_keys_;
    std::unordered_map<std::string, sim::RegisteredMesh> mesh_table_;
};

} // namespace

std::unique_ptr<ISimulation> create_simulation() {
    return std::make_unique<SimulationEngine>();
}

} // namespace aim
