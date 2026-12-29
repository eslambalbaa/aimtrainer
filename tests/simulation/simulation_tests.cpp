#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-W#warnings"
#endif
#include <doctest/doctest.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include "core/app_config.hpp"
#include "core/i_movement.hpp"
#include "core/i_simulation.hpp"
#include "math/vk_math.hpp"

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using namespace aim;

class FakeStaticMovement final : public IMovementBehavior {
public:
    [[nodiscard]] std::string_view type_name() const noexcept override { return "static"; }
    void reset(TargetKinematics&, const MovementParams&, const MovementBounds&,
               std::uint64_t) override {}
    void update(TargetKinematics& state, float dt, const MovementParams&,
                const MovementBounds&) override {
        state.age_seconds += dt;
    }
};

class FakeMovementRegistry final : public IMovementRegistry {
public:
    FakeMovementRegistry() {
        factories_["static"] = [] {
            return std::make_unique<FakeStaticMovement>();
        };
    }

    Status register_behavior(std::string type_name, FactoryFn factory) override {
        factories_[std::move(type_name)] = std::move(factory);
        return Status::ok_status();
    }

    [[nodiscard]] Result<std::unique_ptr<IMovementBehavior>>
    create(std::string_view type_name) const override {
        const auto it = factories_.find(std::string(type_name));
        if (it == factories_.end()) {
            return Result<std::unique_ptr<IMovementBehavior>>(ErrorCode::NotFound,
                                                              "Unknown movement");
        }
        return it->second();
    }

    [[nodiscard]] bool has(std::string_view type_name) const override {
        return factories_.find(std::string(type_name)) != factories_.end();
    }

    [[nodiscard]] std::vector<std::string> registered_types() const override {
        std::vector<std::string> keys;
        keys.reserve(factories_.size());
        for (const auto& [k, _] : factories_) {
            keys.push_back(k);
        }
        return keys;
    }

private:
    std::unordered_map<std::string, FactoryFn> factories_;
};

ScenarioDefinition make_base_scenario(ScenarioMode mode) {
    ScenarioDefinition s;
    s.id = "test_scenario";
    s.name = "Test Scenario";
    s.mode = mode;
    s.duration_seconds = 10.0f;
    s.countdown_seconds = 0.0f;
    s.arena.player_spawn = {0.0f, 1.7f, 8.0f};
    s.spawn.pattern = "fixed_points";
    s.spawn.fixed_points = {{0.0f, 1.7f, 0.0f}};
    s.spawn.simultaneous_targets = 1;
    s.spawn.respawn_delay_s = 0.0f;

    TargetArchetype t;
    t.id = "orb";
    t.shape = HitShapeType::Sphere;
    t.radius = 0.5f;
    t.max_hp = 1.0f;
    t.movement.type = "static";
    s.targets.push_back(t);
    return s;
}

CollisionMesh make_unit_quad_mesh() {
    CollisionMesh mesh;
    mesh.positions = {
        {-0.5f, -0.5f, 0.0f},
        {0.5f, -0.5f, 0.0f},
        {0.5f, 0.5f, 0.0f},
        {-0.5f, 0.5f, 0.0f},
    };
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.local_bounds = math::AABB{{-0.5f, -0.5f, -0.01f}, {0.5f, 0.5f, 0.01f}};
    return mesh;
}

} // namespace

TEST_CASE("Exact cm/360 and DPI yaw rotation invariance") {
    FakeMovementRegistry registry;
    auto sim = create_simulation();
    REQUIRE(sim->initialize(registry).ok());

    const ScenarioDefinition scenario = make_base_scenario(ScenarioMode::Clicking);
    AimConfig aim_cfg;
    aim_cfg.cm_per_360 = 32.5f;
    aim_cfg.mouse_dpi = 1600.0f;
    aim_cfg.fov_degrees = 103.0f;
    aim_cfg.fov_mode = FovMode::Horizontal16x9;
    REQUIRE(sim->load_scenario(scenario, aim_cfg, 42).ok());
    sim->start_run();

    const float counts_for_360 = (aim_cfg.cm_per_360 / kCmPerInch) * aim_cfg.mouse_dpi;
    const int steps = 100;
    const float dx_per_step = counts_for_360 / static_cast<float>(steps);

    const math::vec3 initial_forward = sim->camera().forward();
    std::vector<SimEvent> events;
    FrameTiming timing;
    timing.dt_seconds = 0.005;

    for (int i = 0; i < steps; ++i) {
        InputSnapshot in;
        in.mouse_dx = dx_per_step;
        sim->step(timing, in, events);
    }

    CHECK(std::fabs(sim->camera().yaw_rad) < 1.0e-4f);
    CHECK(math::distance(sim->camera().forward(), initial_forward) < 1.0e-4f);

    // Moving mouse up (negative dy) with invert_y=false increases pitch toward +Y.
    InputSnapshot pitch_in;
    pitch_in.mouse_dy = -500.0f;
    sim->step(timing, pitch_in, events);
    CHECK(sim->camera().pitch_rad > 0.0f);
    CHECK(sim->camera().forward().y > 0.0f);
}

TEST_CASE("Analytical ray-sphere, ray-capsule, and ray-mesh hit detection and nearest hit") {
    FakeMovementRegistry registry;
    auto sim = create_simulation();
    REQUIRE(sim->initialize(registry).ok());

    SUBCASE("Nearest sphere selection") {
        auto scenario = make_base_scenario(ScenarioMode::Clicking);
        scenario.spawn.fixed_points = {{0.0f, 1.7f, 2.0f}, {0.0f, 1.7f, -4.0f}};
        scenario.spawn.simultaneous_targets = 2;
        scenario.weapon.fire_rate_hz = 100.0f;
        REQUIRE(sim->load_scenario(scenario, AimConfig{}, 7).ok());
        sim->start_run();

        // Identify the closer target (z=2 is 6m from player at z=8; z=-4 is 12m away).
        TargetId near_id;
        for (const auto& t : sim->targets()) {
            if (t.transform.position.z > 0.0f) {
                near_id = t.id;
            }
        }
        REQUIRE(near_id.valid());

        InputSnapshot fire;
        fire.mouse_pressed[static_cast<std::size_t>(MouseButton::Left)] = true;
        fire.mouse_down[static_cast<std::size_t>(MouseButton::Left)] = true;
        FrameTiming timing;
        timing.dt_seconds = 0.016;
        std::vector<SimEvent> events;
        sim->step(timing, fire, events);

        bool hit_near = false;
        for (const auto& ev : events) {
            if (ev.type == SimEvent::Type::TargetHit) {
                CHECK(ev.target_id == near_id);
                hit_near = true;
            }
        }
        CHECK(hit_near);
    }

    SUBCASE("Capsule hit and miss") {
        auto scenario = make_base_scenario(ScenarioMode::Clicking);
        scenario.targets[0].shape = HitShapeType::Capsule;
        scenario.targets[0].radius = 0.25f;
        scenario.targets[0].half_height = 0.6f;
        // Center capsule at y=2.1 so aiming straight ahead at y=1.7 hits the lower cylinder/cap.
        scenario.spawn.fixed_points = {{0.0f, 2.1f, 0.0f}};
        REQUIRE(sim->load_scenario(scenario, AimConfig{}, 9).ok());
        sim->start_run();

        FrameTiming timing;
        timing.dt_seconds = 0.016;
        InputSnapshot fire;
        fire.mouse_pressed[static_cast<std::size_t>(MouseButton::Left)] = true;
        std::vector<SimEvent> events;
        sim->step(timing, fire, events);

        CHECK(sim->metrics().shots_fired == 1u);
        CHECK(sim->metrics().shots_hit == 1u);
        CHECK(sim->metrics().kills == 1u);
    }

    SUBCASE("Mesh collision hit and visual handle binding") {
        auto scenario = make_base_scenario(ScenarioMode::Clicking);
        scenario.targets[0].shape = HitShapeType::Mesh;
        scenario.targets[0].mesh_asset = "models/custom_quad.glb";
        scenario.targets[0].radius = 0.05f;
        sim->register_collision_mesh("models/custom_quad.glb", MeshHandle{99},
                                     make_unit_quad_mesh());
        REQUIRE(sim->load_scenario(scenario, AimConfig{}, 11).ok());
        sim->start_run();

        REQUIRE(sim->targets().size() == 1u);
        CHECK(sim->targets()[0].mesh_override == MeshHandle{99});

        FrameTiming timing;
        timing.dt_seconds = 0.016;
        InputSnapshot fire;
        fire.mouse_pressed[static_cast<std::size_t>(MouseButton::Left)] = true;
        std::vector<SimEvent> events;
        sim->step(timing, fire, events);
        CHECK(sim->metrics().shots_hit == 1u);
    }
}

TEST_CASE("Tracking mode Time-on-Target percentage and tick events") {
    FakeMovementRegistry registry;
    auto sim = create_simulation();
    REQUIRE(sim->initialize(registry).ok());

    auto scenario = make_base_scenario(ScenarioMode::Tracking);
    scenario.weapon.continuous_beam = true;
    scenario.weapon.fire_rate_hz = 10.0f;
    scenario.weapon.damage_per_hit = 1.0f;
    scenario.targets[0].max_hp = 10000.0f;
    scenario.scoring.points_per_second_on_target = 100.0f;
    scenario.scoring.multiply_by_accuracy = false;
    REQUIRE(sim->load_scenario(scenario, AimConfig{}, 123).ok());
    sim->start_run();

    FrameTiming timing;
    timing.dt_seconds = 0.05;
    std::vector<SimEvent> events;
    InputSnapshot idle;

    // 1.0s on target -> 100% ToT.
    int hit_ticks = 0;
    for (int i = 0; i < 20; ++i) {
        sim->step(timing, idle, events);
        for (const auto& ev : events) {
            if (ev.type == SimEvent::Type::TrackingTickHit) {
                ++hit_ticks;
            }
        }
    }
    CHECK(hit_ticks >= 9);
    CHECK(static_cast<double>(sim->metrics().time_on_target_percent()) ==
          doctest::Approx(100.0).epsilon(0.01));
    CHECK(sim->metrics().score == doctest::Approx(100.0).epsilon(0.02));

    // Turn 90 degrees away and track for 1.0s off target -> 50% ToT.
    InputSnapshot turn_away;
    turn_away.mouse_dx = ((AimConfig{}.cm_per_360 / kCmPerInch) * AimConfig{}.mouse_dpi) * 0.25f;
    sim->step(timing, turn_away, events);
    for (int i = 0; i < 19; ++i) {
        sim->step(timing, idle, events);
    }
    CHECK(static_cast<double>(sim->metrics().time_on_target_percent()) ==
          doctest::Approx(50.0).epsilon(0.02));
}

TEST_CASE("Switching mode multi-tick HP, regen, TTK, respawn, and run completion") {
    FakeMovementRegistry registry;
    auto sim = create_simulation();
    REQUIRE(sim->initialize(registry).ok());

    auto scenario = make_base_scenario(ScenarioMode::Switching);
    scenario.duration_seconds = 1.5f;
    scenario.weapon.automatic = true;
    scenario.weapon.fire_rate_hz = 10.0f;
    scenario.weapon.damage_per_hit = 40.0f;
    scenario.targets[0].max_hp = 100.0f;
    scenario.targets[0].hp_regen_per_sec = 50.0f;
    scenario.targets[0].regen_delay_s = 0.2f;
    scenario.scoring.points_per_hit = 10.0f;
    scenario.scoring.points_per_kill = 100.0f;
    scenario.scoring.multiply_by_accuracy = false;
    REQUIRE(sim->load_scenario(scenario, AimConfig{}, 555).ok());
    sim->start_run();

    FrameTiming timing;
    timing.dt_seconds = 0.05;
    std::vector<SimEvent> events;
    InputSnapshot hold_fire;
    hold_fire.mouse_down[static_cast<std::size_t>(MouseButton::Left)] = true;
    InputSnapshot no_fire;

    // 1 shot deals 40 dmg -> HP = 60.
    sim->step(timing, hold_fire, events);
    REQUIRE(sim->targets().size() == 1u);
    CHECK(static_cast<double>(sim->targets()[0].hp) == doctest::Approx(60.0));

    // Wait 0.4s without firing: 0.2s delay + 0.2s regen at 50/s -> HP regenerates by ~10.
    for (int i = 0; i < 8; ++i) {
        sim->step(timing, no_fire, events);
    }
    CHECK(sim->targets()[0].hp > 65.0f);

    // Hold fire until kill (3 ticks at 0.1s intervals = ~200ms TTK) and completion.
    bool saw_kill = false;
    bool saw_complete = false;
    for (int i = 0; i < 40; ++i) {
        sim->step(timing, hold_fire, events);
        for (const auto& ev : events) {
            if (ev.type == SimEvent::Type::TargetKilled) {
                saw_kill = true;
            }
            if (ev.type == SimEvent::Type::RunCompleted) {
                saw_complete = true;
            }
        }
    }

    CHECK(saw_kill);
    CHECK(saw_complete);
    CHECK(sim->metrics().phase == RunPhase::Completed);
    CHECK(sim->metrics().kills >= 1u);
    CHECK(sim->metrics().average_ttk_ms > 0.0f);
    REQUIRE(sim->last_run_summary().has_value());
    CHECK(sim->last_run_summary()->completed_full_duration);
    CHECK(sim->last_run_summary()->kills == sim->metrics().kills);
}

TEST_CASE("Countdown ticks, pause/resume, grid spawn non-overlap, and magazine reload") {
    FakeMovementRegistry registry;
    auto sim = create_simulation();
    REQUIRE(sim->initialize(registry).ok());

    auto scenario = make_base_scenario(ScenarioMode::Clicking);
    scenario.countdown_seconds = 2.0f;
    scenario.spawn.pattern = "grid";
    scenario.spawn.grid_cols = 4;
    scenario.spawn.grid_rows = 4;
    scenario.spawn.grid_spacing = 1.0f;
    scenario.spawn.simultaneous_targets = 3;
    scenario.weapon.magazine_size = 2;
    scenario.weapon.reload_time_s = 0.5f;
    scenario.weapon.fire_rate_hz = 100.0f;
    REQUIRE(sim->load_scenario(scenario, AimConfig{}, 777).ok());
    sim->start_run();

    CHECK(sim->metrics().phase == RunPhase::Countdown);
    REQUIRE(sim->targets().size() == 3u);
    for (std::size_t i = 0; i < sim->targets().size(); ++i) {
        for (std::size_t j = i + 1; j < sim->targets().size(); ++j) {
            CHECK(math::distance(sim->targets()[i].transform.position,
                                 sim->targets()[j].transform.position) >= 0.99f);
        }
    }

    FrameTiming timing;
    timing.dt_seconds = 0.5;
    InputSnapshot idle;
    std::vector<SimEvent> events;

    // Step through 2.0s countdown (0.1s clamped per step -> 20 steps).
    int countdown_ticks = 0;
    bool started = false;
    for (int i = 0; i < 20; ++i) {
        sim->step(timing, idle, events);
        for (const auto& ev : events) {
            if (ev.type == SimEvent::Type::CountdownTick) {
                ++countdown_ticks;
            }
            if (ev.type == SimEvent::Type::RunStarted) {
                started = true;
            }
        }
    }
    CHECK(countdown_ticks == 2);
    CHECK(started);
    CHECK(sim->metrics().phase == RunPhase::Active);

    // Pause freezes elapsed time.
    sim->set_paused(true);
    CHECK(sim->metrics().phase == RunPhase::Paused);
    const float elapsed_before = sim->metrics().time_elapsed_s;
    sim->step(timing, idle, events);
    CHECK(sim->metrics().time_elapsed_s == elapsed_before);
    sim->set_paused(false);
    CHECK(sim->metrics().phase == RunPhase::Active);

    // Fire 2 rounds -> triggers automatic reload, completes after 0.5s.
    InputSnapshot fire;
    fire.mouse_pressed[static_cast<std::size_t>(MouseButton::Left)] = true;
    timing.dt_seconds = 0.05;
    sim->step(timing, fire, events);
    CHECK(sim->metrics().ammo_in_magazine == 1u);
    sim->step(timing, fire, events);
    CHECK(sim->metrics().ammo_in_magazine == 0u);
    CHECK(sim->metrics().reloading);

    for (int i = 0; i < 12; ++i) {
        sim->step(timing, idle, events);
    }
    CHECK(!sim->metrics().reloading);
    CHECK(sim->metrics().ammo_in_magazine == 2u);
}

TEST_CASE("Scenario validation rejects unknown movement types and non-finite weapon fields") {
    FakeMovementRegistry registry;
    auto sim = create_simulation();
    REQUIRE(sim->initialize(registry).ok());

    auto bad_move = make_base_scenario(ScenarioMode::Clicking);
    bad_move.targets[0].movement.type = "not_registered";
    CHECK(sim->load_scenario(bad_move, AimConfig{}, 1).code() == ErrorCode::ValidationFailed);

    auto bad_weapon = make_base_scenario(ScenarioMode::Clicking);
    bad_weapon.weapon.fire_rate_hz = std::numeric_limits<float>::quiet_NaN();
    CHECK(sim->load_scenario(bad_weapon, AimConfig{}, 1).code() == ErrorCode::ValidationFailed);

    auto bad_damage = make_base_scenario(ScenarioMode::Clicking);
    bad_damage.weapon.damage_per_hit = -1.0f;
    CHECK(sim->load_scenario(bad_damage, AimConfig{}, 1).code() == ErrorCode::ValidationFailed);
}

TEST_CASE("Tracking final step clamps to duration and counts unengaged time") {
    FakeMovementRegistry registry;
    auto sim = create_simulation();
    REQUIRE(sim->initialize(registry).ok());

    auto scenario = make_base_scenario(ScenarioMode::Tracking);
    scenario.duration_seconds = 0.15f;
    scenario.weapon.continuous_beam = false;
    scenario.weapon.fire_rate_hz = 20.0f;
    scenario.targets[0].max_hp = 10000.0f;
    REQUIRE(sim->load_scenario(scenario, AimConfig{}, 42).ok());
    sim->start_run();

    FrameTiming timing;
    timing.dt_seconds = 0.1;
    std::vector<SimEvent> events;
    InputSnapshot held;
    held.mouse_down[static_cast<std::size_t>(MouseButton::Left)] = true;
    InputSnapshot released;

    // 0.1s engaged on target, then final 0.1s frame crosses 0.15s boundary (effective 0.05s)
    // unengaged.
    sim->step(timing, held, events);
    sim->step(timing, released, events);

    CHECK(sim->metrics().phase == RunPhase::Completed);
    CHECK(sim->metrics().tracking_total_time_s == doctest::Approx(0.15).epsilon(1.0e-4));
    CHECK(sim->metrics().tracking_time_on_target_s == doctest::Approx(0.10).epsilon(1.0e-4));
    CHECK(static_cast<double>(sim->metrics().time_on_target_percent()) ==
          doctest::Approx(66.6667).epsilon(0.01));
}

TEST_CASE("Headshot-only capsule targets require head hits and WASD movement works when enabled") {
    FakeMovementRegistry registry;
    auto sim = create_simulation();
    REQUIRE(sim->initialize(registry).ok());

    auto scenario = make_base_scenario(ScenarioMode::Clicking);
    scenario.arena.allow_player_movement = true;
    scenario.targets[0].shape = HitShapeType::Capsule;
    scenario.targets[0].radius = 0.28f;
    scenario.targets[0].half_height = 0.52f;
    scenario.targets[0].headshot_only = true;
    // Place torso at eye height (y=1.7) so straight-ahead shot hits body, not head (y=2.36).
    scenario.spawn.fixed_points = {{0.0f, 1.7f, 0.0f}};
    REQUIRE(sim->load_scenario(scenario, AimConfig{}, 99).ok());
    sim->start_run();

    FrameTiming timing;
    timing.dt_seconds = 0.05;
    std::vector<SimEvent> events;
    InputSnapshot fire_only;
    fire_only.mouse_pressed[static_cast<std::size_t>(MouseButton::Left)] = true;
    sim->step(timing, fire_only, events);
    CHECK(sim->metrics().kills == 0u);

    // Place target so head center (1.0 + 0.82 * 0.80 = 1.656) aligns with eye height (y=1.7).
    scenario.spawn.fixed_points = {{0.0f, 1.0f, 0.0f}};
    REQUIRE(sim->load_scenario(scenario, AimConfig{}, 100).ok());
    sim->start_run();
    sim->step(timing, fire_only, events);
    CHECK(sim->metrics().kills == 1u);

    InputSnapshot strafe_right;
    strafe_right.keys_down[static_cast<std::size_t>(Key::D)] = true;
    const float start_x = sim->camera().position.x;
    sim->step(timing, strafe_right, events);
    CHECK(sim->camera().position.x > start_x + 0.1f);
}
