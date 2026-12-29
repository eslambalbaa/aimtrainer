#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "core/i_movement.hpp"
#include "core/i_scenario.hpp"
#include "math/vk_math.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

std::filesystem::path repo_root() {
    return std::filesystem::path(AIMTRAINER_SOURCE_DIR);
}

std::filesystem::path build_root() {
    return std::filesystem::path(AIMTRAINER_BINARY_DIR);
}

void write_text_file(const std::filesystem::path& path, std::string_view text) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.good());
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    CHECK(out.good());
}

bool contains_id(const std::vector<std::string>& ids, std::string_view id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

struct TempDir {
    std::filesystem::path path;

    explicit TempDir(std::filesystem::path value) : path(std::move(value)) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

class CustomDrift final : public aim::IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "custom_drift"; }

    void reset(aim::TargetKinematics& state, const aim::MovementParams&, const aim::MovementBounds&,
               std::uint64_t) override {
        state.velocity = {1.5f, 0.0f, 0.0f};
        state.age_seconds = 0.0f;
    }

    void update(aim::TargetKinematics& state, float dt_seconds, const aim::MovementParams&,
                const aim::MovementBounds&) override {
        state.position += state.velocity * dt_seconds;
        state.age_seconds += dt_seconds;
    }
};

aim::MovementParams make_params(std::string_view type) {
    aim::MovementParams params;
    params.type = std::string(type);
    params.speed_min = 2.0f;
    params.speed_max = 4.0f;
    params.acceleration = 30.0f;
    params.direction_change_min_s = 0.3f;
    params.direction_change_max_s = 0.8f;
    params.amplitude = 2.0f;
    params.frequency_hz = 0.4f;
    params.gravity = 9.81f;
    params.restitution = 1.0f;
    params.orbit_radius = 3.0f;
    params.vertical_amplitude = 0.7f;
    return params;
}

std::vector<aim::math::vec3> run_movement(std::string_view type, std::uint64_t seed,
                                          const aim::IMovementRegistry& registry,
                                          const aim::MovementParams& params,
                                          const aim::MovementBounds& bounds) {
    auto behavior = registry.create(type);
    REQUIRE(behavior.ok());
    aim::TargetKinematics kinematics;
    kinematics.position = {0.5f, 2.0f, -1.5f};
    behavior.value()->reset(kinematics, params, bounds, seed);
    std::vector<aim::math::vec3> positions;
    positions.reserve(1501);
    positions.push_back(kinematics.position);
    constexpr float kDt = 1.0f / 120.0f;
    for (int i = 0; i < 1500; ++i) {
        behavior.value()->update(kinematics, kDt, params, bounds);
        positions.push_back(kinematics.position);
    }
    return positions;
}

constexpr const char* kValidScenario = R"({
  "schema_version": 1,
  "id": "hot_target",
  "name": "Hot Target",
  "mode": "clicking",
  "duration_seconds": 30.0,
  "targets": [
    { "id": "t", "movement": { "type": "static" } }
  ]
})";

constexpr const char* kValidPlaylist = R"({
  "schema_version": 1,
  "id": "hot_list",
  "name": "Hot List",
  "entries": [
    { "scenario_id": "hot_target", "play_count": 2 }
  ]
})";

} // namespace

TEST_CASE("starter scenarios and playlists load from the repository") {
    auto repo = aim::create_scenario_repository();
    REQUIRE(repo != nullptr);
    const auto root = repo_root();
    const aim::Status init = repo->initialize(root / "scenarios", root / "playlists");
    REQUIRE_MESSAGE(init.ok(), init.message());

    const auto scenarios = repo->list_scenarios();
    CHECK(scenarios.size() >= 5);
    for (std::string_view id :
         {"gridshot", "microflick", "fast_strafes", "target_switch", "smooth_tracking"}) {
        const auto found = repo->find_scenario(id);
        REQUIRE_MESSAGE(found.ok(), "missing starter scenario: " << id);
        CHECK(found.value().content_hash != 0);
        CHECK(found.value().duration_seconds > 0.0f);
        CHECK_FALSE(found.value().targets.empty());
    }

    const auto gridshot = repo->find_scenario("gridshot");
    REQUIRE(gridshot.ok());
    CHECK(gridshot.value().mode == aim::ScenarioMode::Clicking);
    CHECK(gridshot.value().spawn.pattern == "grid");
    CHECK(gridshot.value().spawn.grid_cols == 4);
    CHECK(gridshot.value().spawn.grid_rows == 4);
    CHECK(gridshot.value().spawn.simultaneous_targets == 3);
    CHECK(static_cast<double>(gridshot.value().duration_seconds) == doctest::Approx(60.0));
    CHECK(gridshot.value().targets.front().movement.type == "static");

    const auto microflick = repo->find_scenario("microflick");
    REQUIRE(microflick.ok());
    CHECK(microflick.value().mode == aim::ScenarioMode::Clicking);
    CHECK(microflick.value().spawn.pattern == "random_volume");
    CHECK(microflick.value().targets.front().radius < 0.3f);
    CHECK(microflick.value().targets.front().movement.type == "static");

    const auto fast_strafes = repo->find_scenario("fast_strafes");
    REQUIRE(fast_strafes.ok());
    CHECK(fast_strafes.value().mode == aim::ScenarioMode::Tracking);
    CHECK(fast_strafes.value().weapon.continuous_beam);
    CHECK(fast_strafes.value().targets.front().shape == aim::HitShapeType::Capsule);
    CHECK(fast_strafes.value().targets.front().movement.type == "strafe");

    const auto switching = repo->find_scenario("target_switch");
    REQUIRE(switching.ok());
    CHECK(switching.value().mode == aim::ScenarioMode::Switching);
    CHECK(switching.value().spawn.simultaneous_targets == 4);
    CHECK(switching.value().targets.size() == 2);
    bool has_bounce = false;
    bool has_strafe = false;
    for (const auto& target : switching.value().targets) {
        CHECK(target.max_hp > 1.0f);
        has_bounce = has_bounce || target.movement.type == "bounce";
        has_strafe = has_strafe || target.movement.type == "strafe";
    }
    CHECK(has_bounce);
    CHECK(has_strafe);

    const auto smooth = repo->find_scenario("smooth_tracking");
    REQUIRE(smooth.ok());
    CHECK(smooth.value().mode == aim::ScenarioMode::Tracking);
    CHECK(smooth.value().targets.front().shape == aim::HitShapeType::Sphere);
    CHECK(smooth.value().targets.front().movement.type == "sine_orbit");

    const auto playlists = repo->list_playlists();
    CHECK(playlists.size() >= 2);
    const auto warmup = repo->find_playlist("fundamentals_warmup");
    REQUIRE(warmup.ok());
    REQUIRE(warmup.value().entries.size() == 5);
    CHECK(warmup.value().entries[0].scenario_id == "gridshot");
    CHECK(warmup.value().entries[1].scenario_id == "microflick");
    CHECK(warmup.value().entries[2].scenario_id == "smooth_tracking");
    CHECK(warmup.value().entries[3].scenario_id == "fast_strafes");
    CHECK(warmup.value().entries[4].scenario_id == "target_switch");

    const auto tracking = repo->find_playlist("tracking_focus");
    REQUIRE(tracking.ok());
    REQUIRE(tracking.value().entries.size() == 3);
    CHECK(tracking.value().entries[0].scenario_id == "smooth_tracking");
    CHECK(tracking.value().entries[0].play_count == 2);
    CHECK(tracking.value().entries[1].scenario_id == "fast_strafes");
    CHECK(tracking.value().entries[1].play_count == 2);
    CHECK(tracking.value().entries[2].scenario_id == "target_switch");
    CHECK(tracking.value().entries[2].play_count == 1);

    for (const auto& scenario : scenarios) {
        const aim::Status validation = repo->validate_scenario_file(scenario.source_path);
        CHECK_MESSAGE(validation.ok(), validation.message());
    }

    const auto missing = repo->find_scenario("does_not_exist");
    CHECK_FALSE(missing.ok());
    CHECK(missing.error().code == aim::ErrorCode::NotFound);
}

TEST_CASE("movement registry supports custom behaviors alongside builtins") {
    auto registry = aim::create_default_movement_registry();
    REQUIRE(registry != nullptr);
    for (std::string_view type : {"static", "strafe", "bounce", "sine_orbit", "crouch_strafe",
                                  "jiggle_peek", "popcorn", "spiral_glide"}) {
        CHECK(registry->has(type));
    }
    CHECK(registry->registered_types().size() >= 8);

    const auto static_before = registry->create("static");
    REQUIRE(static_before.ok());
    CHECK(static_before.value()->type_name() == "static");

    const aim::Status registered =
        registry->register_behavior("custom_drift", [] { return std::make_unique<CustomDrift>(); });
    CHECK(registered.ok());
    CHECK(registry->has("custom_drift"));

    const auto custom = registry->create("custom_drift");
    REQUIRE(custom.ok());
    CHECK(custom.value()->type_name() == "custom_drift");

    const auto static_after = registry->create("static");
    CHECK(static_after.ok());

    CHECK_FALSE(
        registry->register_behavior("static", [] { return std::make_unique<CustomDrift>(); }).ok());
    CHECK_FALSE(
        registry->register_behavior("", [] { return std::make_unique<CustomDrift>(); }).ok());
    CHECK_FALSE(
        registry->register_behavior("null_factory", aim::IMovementRegistry::FactoryFn{}).ok());

    const auto unknown = registry->create("nonexistent");
    CHECK_FALSE(unknown.ok());
    CHECK(unknown.error().code == aim::ErrorCode::NotFound);
}

TEST_CASE("builtin movements stay inside bounds and are deterministic") {
    auto registry = aim::create_default_movement_registry();
    REQUIRE(registry != nullptr);
    aim::MovementBounds bounds;
    bounds.world_bounds =
        aim::math::AABB::from_center_extents({0.0f, 2.5f, 0.0f}, {8.0f, 2.5f, 4.0f});
    bounds.player_position = {0.0f, 1.7f, 8.0f};
    constexpr float kTolerance = 1.0e-3f;

    for (std::string_view type : {"static", "strafe", "bounce", "sine_orbit", "crouch_strafe",
                                  "jiggle_peek", "popcorn", "spiral_glide"}) {
        const aim::MovementParams params = make_params(type);
        const auto first = run_movement(type, 1337, *registry, params, bounds);
        const auto second = run_movement(type, 1337, *registry, params, bounds);
        REQUIRE(first.size() == second.size());

        bool deterministic = true;
        bool inside_bounds = true;
        bool moved = false;
        for (std::size_t i = 0; i < first.size(); ++i) {
            deterministic =
                deterministic && aim::math::distance(first[i], second[i]) <= aim::math::kEpsilon;
            const aim::math::vec3& p = first[i];
            inside_bounds = inside_bounds && p.x >= bounds.world_bounds.min.x - kTolerance &&
                            p.x <= bounds.world_bounds.max.x + kTolerance &&
                            p.y >= bounds.world_bounds.min.y - kTolerance &&
                            p.y <= bounds.world_bounds.max.y + kTolerance &&
                            p.z >= bounds.world_bounds.min.z - kTolerance &&
                            p.z <= bounds.world_bounds.max.z + kTolerance;
            moved = moved || aim::math::distance(p, first.front()) > 0.01f;
        }
        CAPTURE(type);
        CHECK(deterministic);
        CHECK(inside_bounds);
        if (type == "static") {
            CHECK_FALSE(moved);
        } else {
            CHECK(moved);
        }
    }
}

TEST_CASE("hot reload detects added, modified, and removed files and preserves last good state") {
    const std::filesystem::path base = build_root() / "temp" / "scenarios_hot_reload";
    TempDir temp(base);
    const std::filesystem::path scenarios_dir = base / "scenarios";
    const std::filesystem::path playlists_dir = base / "playlists";
    std::error_code ec;
    std::filesystem::create_directories(scenarios_dir, ec);
    REQUIRE_FALSE(ec);
    std::filesystem::create_directories(playlists_dir, ec);
    REQUIRE_FALSE(ec);

    auto repo = aim::create_scenario_repository();
    REQUIRE(repo != nullptr);
    const aim::Status init = repo->initialize(scenarios_dir, playlists_dir);
    REQUIRE_MESSAGE(init.ok(), init.message());
    CHECK(repo->list_scenarios().empty());
    CHECK(repo->list_playlists().empty());

    write_text_file(scenarios_dir / "hot.json", kValidScenario);
    write_text_file(playlists_dir / "hot_list.json", kValidPlaylist);
    aim::HotReloadEvent event = repo->poll_hot_reload();
    CHECK(event.errors.empty());
    CHECK(event.has_changes());
    CHECK(contains_id(event.modified_scenario_ids, "hot_target"));
    CHECK(contains_id(event.modified_playlist_ids, "hot_list"));
    const auto loaded = repo->find_scenario("hot_target");
    REQUIRE(loaded.ok());
    CHECK(static_cast<double>(loaded.value().duration_seconds) == doctest::Approx(30.0));

    event = repo->poll_hot_reload();
    CHECK_FALSE(event.has_changes());
    CHECK(event.errors.empty());

    std::string updated = kValidScenario;
    const std::string old_value = "30.0";
    const std::string new_value = "42.0";
    const std::size_t position = updated.find(old_value);
    REQUIRE(position != std::string::npos);
    updated.replace(position, old_value.size(), new_value);
    write_text_file(scenarios_dir / "hot.json", updated);
    event = repo->poll_hot_reload();
    CHECK(event.errors.empty());
    CHECK(contains_id(event.modified_scenario_ids, "hot_target"));
    auto modified = repo->find_scenario("hot_target");
    REQUIRE(modified.ok());
    CHECK(static_cast<double>(modified.value().duration_seconds) == doctest::Approx(42.0));

    write_text_file(scenarios_dir / "hot.json", "{ \"schema_version\": 1, \"id\": \"hot_target\"");
    event = repo->poll_hot_reload();
    CHECK_FALSE(event.errors.empty());
    CHECK_FALSE(event.has_changes());
    modified = repo->find_scenario("hot_target");
    REQUIRE(modified.ok());
    CHECK(static_cast<double>(modified.value().duration_seconds) == doctest::Approx(42.0));

    write_text_file(
        scenarios_dir / "hot.json",
        R"({"schema_version":1,"id":"hot_target","name":"Hot Target","mode":"clicking",)"
        R"("duration_seconds":-5,"targets":[{"id":"t","movement":{"type":"static"}}]})");
    event = repo->poll_hot_reload();
    CHECK_FALSE(event.errors.empty());
    modified = repo->find_scenario("hot_target");
    REQUIRE(modified.ok());
    CHECK(static_cast<double>(modified.value().duration_seconds) == doctest::Approx(42.0));

    std::filesystem::remove(scenarios_dir / "hot.json", ec);
    REQUIRE_FALSE(ec);
    event = repo->poll_hot_reload();
    CHECK(contains_id(event.modified_scenario_ids, "hot_target"));
    CHECK_FALSE(repo->find_scenario("hot_target").ok());
    CHECK(repo->list_scenarios().empty());

    std::filesystem::remove(playlists_dir / "hot_list.json", ec);
    REQUIRE_FALSE(ec);
    event = repo->poll_hot_reload();
    CHECK(contains_id(event.modified_playlist_ids, "hot_list"));
    CHECK_FALSE(repo->find_playlist("hot_list").ok());
    CHECK(repo->list_playlists().empty());
}

TEST_CASE("validate_scenario_file reports missing, malformed, and invalid files") {
    TempDir temp(build_root() / "temp" / "scenarios_validate");
    auto repo = aim::create_scenario_repository();
    REQUIRE(repo != nullptr);

    const aim::Status missing = repo->validate_scenario_file(temp.path / "missing.json");
    CHECK_FALSE(missing.ok());
    CHECK(missing.code() == aim::ErrorCode::NotFound);

    const std::filesystem::path malformed_path = temp.path / "malformed.json";
    write_text_file(malformed_path, "{ not json");
    const aim::Status malformed = repo->validate_scenario_file(malformed_path);
    CHECK_FALSE(malformed.ok());
    CHECK(malformed.code() == aim::ErrorCode::ParseError);
    CHECK(malformed.message().find("malformed.json") != std::string::npos);

    const std::filesystem::path invalid_path = temp.path / "invalid.json";
    write_text_file(
        invalid_path,
        R"({"schema_version":1,"id":"bad id","name":"Bad","mode":"clicking",)"
        R"("duration_seconds":10,"targets":[{"id":"t","movement":{"type":"static"}}]})");
    const aim::Status invalid = repo->validate_scenario_file(invalid_path);
    CHECK_FALSE(invalid.ok());
    CHECK(invalid.code() == aim::ErrorCode::ValidationFailed);
    CHECK(invalid.message().find("invalid.json") != std::string::npos);

    const std::filesystem::path valid_path = temp.path / "valid.json";
    write_text_file(valid_path, kValidScenario);
    CHECK(repo->validate_scenario_file(valid_path).ok());

    const aim::Status missing_dirs =
        repo->initialize(temp.path / "no_scenarios", temp.path / "no_playlists");
    CHECK_FALSE(missing_dirs.ok());
    CHECK(missing_dirs.code() == aim::ErrorCode::NotFound);
}

TEST_CASE("duplicate scenario hot-reload promotes remaining file when winner is removed") {
    const std::filesystem::path base = build_root() / "temp" / "scenarios_dup_promote";
    TempDir temp(base);
    const std::filesystem::path scenarios_dir = base / "scenarios";
    const std::filesystem::path playlists_dir = base / "playlists";
    std::error_code ec;
    std::filesystem::create_directories(scenarios_dir, ec);
    std::filesystem::create_directories(playlists_dir, ec);

    write_text_file(scenarios_dir / "a_winner.json", kValidScenario);
    std::string loser = kValidScenario;
    const std::size_t pos = loser.find("30.0");
    REQUIRE(pos != std::string::npos);
    loser.replace(pos, 4, "45.0");
    write_text_file(scenarios_dir / "b_loser.json", loser);

    auto repo = aim::create_scenario_repository();
    const aim::Status init = repo->initialize(scenarios_dir, playlists_dir);
    CHECK_FALSE(init.ok());
    const auto first = repo->find_scenario("hot_target");
    REQUIRE(first.ok());
    CHECK(static_cast<double>(first.value().duration_seconds) == doctest::Approx(30.0));

    std::filesystem::remove(scenarios_dir / "a_winner.json", ec);
    REQUIRE_FALSE(ec);
    const aim::HotReloadEvent ev = repo->poll_hot_reload();
    CHECK(ev.errors.empty());
    CHECK(contains_id(ev.modified_scenario_ids, "hot_target"));
    const auto promoted = repo->find_scenario("hot_target");
    REQUIRE(promoted.ok());
    CHECK(static_cast<double>(promoted.value().duration_seconds) == doctest::Approx(45.0));
}

TEST_CASE("jiggle peek near wall and crouch strafe in shipped volumes move properly") {
    auto registry = aim::create_default_movement_registry();
    REQUIRE(registry != nullptr);

    // Jiggle peek spawned right next to the +X boundary must not freeze.
    auto jiggle = registry->create("jiggle_peek");
    REQUIRE(jiggle.ok());
    aim::MovementParams jp = make_params("jiggle_peek");
    jp.amplitude = 1.8f;
    jp.direction_change_min_s = 0.1f;
    jp.direction_change_max_s = 0.2f;
    aim::MovementBounds jbounds;
    jbounds.world_bounds = {{-5.2f, 0.90f, -5.5f}, {5.2f, 0.95f, -2.5f}};
    aim::TargetKinematics jk;
    jk.position = {4.8f, 0.92f, -4.0f};
    jiggle.value()->reset(jk, jp, jbounds, 7);
    float min_x = jk.position.x;
    float max_x = jk.position.x;
    for (int i = 0; i < 400; ++i) {
        jiggle.value()->update(jk, 1.0f / 60.0f, jp, jbounds);
        min_x = std::min(min_x, jk.position.x);
        max_x = std::max(max_x, jk.position.x);
    }
    CHECK((max_x - min_x) > 0.5f);

    // Crouch strafe in desert_crouch_duels vertical bounds must visibly crouch.
    auto crouch = registry->create("crouch_strafe");
    REQUIRE(crouch.ok());
    aim::MovementParams cp = make_params("crouch_strafe");
    cp.vertical_amplitude = 0.34f;
    aim::MovementBounds cbounds;
    cbounds.world_bounds = {{-5.8f, 0.56f, -6.5f}, {5.8f, 0.95f, -2.2f}};
    aim::TargetKinematics ck;
    ck.position = {0.0f, 0.90f, -4.0f};
    crouch.value()->reset(ck, cp, cbounds, 19);
    float min_y = ck.position.y;
    float max_y = ck.position.y;
    for (int i = 0; i < 600; ++i) {
        crouch.value()->update(ck, 1.0f / 60.0f, cp, cbounds);
        min_y = std::min(min_y, ck.position.y);
        max_y = std::max(max_y, ck.position.y);
    }
    CHECK((max_y - min_y) > 0.20f);
}
