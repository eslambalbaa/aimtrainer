#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "core/app_config.hpp"
#include "core/content_catalog.hpp"
#include "core/i_simulation.hpp"
#include "core/result.hpp"
#include "core/types.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>

using namespace aim::math;

namespace {

bool feq(float actual, float expected, float eps = 1.0e-4f) {
    return std::fabs(actual - expected) <= eps;
}

bool veq3(const vec3& actual, const vec3& expected, float eps = 1.0e-4f) {
    return feq(actual.x, expected.x, eps) && feq(actual.y, expected.y, eps) &&
           feq(actual.z, expected.z, eps);
}

vec3 project_point(const mat4& matrix, const vec3& point) {
    return transform_point(matrix, point);
}

} // namespace

TEST_CASE("Status reports ok and carries error code and message") {
    const aim::Status ok_status = aim::Status::ok_status();
    CHECK(ok_status.ok());
    CHECK(static_cast<bool>(ok_status));
    CHECK(ok_status.code() == aim::ErrorCode::Ok);
    CHECK(ok_status.message().empty());

    const aim::Status default_status;
    CHECK(default_status.ok());

    const aim::Status failure = aim::Status::error(aim::ErrorCode::IoError, "disk gone");
    CHECK_FALSE(failure.ok());
    CHECK_FALSE(static_cast<bool>(failure));
    CHECK(failure.code() == aim::ErrorCode::IoError);
    CHECK(failure.message() == "disk gone");

    const aim::Error error{aim::ErrorCode::ParseError, "bad json"};
    CHECK(error.code == aim::ErrorCode::ParseError);
    CHECK(error.message == "bad json");
}

TEST_CASE("Result carries values errors and fallbacks") {
    aim::Result<int> good(42);
    REQUIRE(good.ok());
    CHECK(static_cast<bool>(good));
    CHECK(good.value() == 42);
    CHECK(good.value_or(-1) == 42);

    aim::Result<int> bad(aim::ErrorCode::NotFound, "missing");
    CHECK_FALSE(bad.ok());
    CHECK_FALSE(static_cast<bool>(bad));
    CHECK(bad.error().code == aim::ErrorCode::NotFound);
    CHECK(bad.error().message == "missing");
    CHECK(bad.value_or(-7) == -7);

    aim::Result<std::string> bad_error(aim::Error{aim::ErrorCode::ValidationFailed, "invalid"});
    CHECK(bad_error.error().code == aim::ErrorCode::ValidationFailed);
    CHECK(bad_error.value_or(std::string("fallback")) == "fallback");

    aim::Result<std::string> moved(std::string("payload"));
    std::string taken = std::move(moved).value();
    CHECK(taken == "payload");

    const aim::Result<double> good_const(2.5);
    CHECK(feq(static_cast<float>(good_const.value()), 2.5f));
    CHECK(feq(static_cast<float>(good_const.value_or(0.0)), 2.5f, 1.0e-6f));
}

TEST_CASE("NonCopyable is movable but not copyable") {
    CHECK_FALSE(std::is_copy_constructible_v<aim::NonCopyable>);
    CHECK_FALSE(std::is_copy_assignable_v<aim::NonCopyable>);
    CHECK(std::is_move_constructible_v<aim::NonCopyable>);
}

TEST_CASE("strong Handles track validity and compare by value and tag") {
    const aim::MeshHandle invalid_mesh;
    CHECK_FALSE(invalid_mesh.valid());
    CHECK_FALSE(static_cast<bool>(invalid_mesh));
    CHECK(invalid_mesh.value == aim::MeshHandle::kInvalid);
    CHECK(invalid_mesh.value == std::numeric_limits<std::uint32_t>::max());

    const aim::MeshHandle mesh{42u};
    const aim::MeshHandle mesh_copy{42u};
    const aim::MeshHandle other_mesh{7u};
    CHECK(mesh.valid());
    CHECK(static_cast<bool>(mesh));
    CHECK(mesh == mesh_copy);
    CHECK_FALSE(mesh == other_mesh);
    CHECK(mesh.value == 42u);

    const aim::TargetId target{42u};
    CHECK(target.valid());
    CHECK_FALSE(std::is_same_v<aim::MeshHandle, aim::TargetId>);
    CHECK_FALSE(std::is_same_v<aim::MeshHandle, aim::MaterialHandle>);
    CHECK_FALSE(std::is_same_v<aim::SoundHandle, aim::TextureHandle>);

    const aim::MaterialHandle material{0u};
    const aim::TextureHandle texture{0u};
    const aim::SoundHandle sound{0u};
    CHECK(material.valid());
    CHECK(texture.valid());
    CHECK(sound.valid());
}

TEST_CASE("Extent2D validity aspect and equality") {
    const aim::Extent2D empty;
    CHECK_FALSE(empty.valid());
    CHECK(feq(empty.aspect_ratio(), 1.0f));

    const aim::Extent2D extent{1920u, 1080u};
    CHECK(extent.valid());
    CHECK(feq(extent.aspect_ratio(), 16.0f / 9.0f));
    CHECK(extent == aim::Extent2D{1920u, 1080u});
    CHECK_FALSE(extent == aim::Extent2D{1280u, 720u});
}

TEST_CASE("Transform builds TRS matrices") {
    aim::Transform identity;
    CHECK(veq3(project_point(identity.to_matrix(), vec3{1.0f, 2.0f, 3.0f}), {1.0f, 2.0f, 3.0f}));

    aim::Transform moved;
    moved.position = vec3{10.0f, 0.0f, -5.0f};
    moved.scale = vec3{2.0f, 2.0f, 2.0f};
    CHECK(veq3(project_point(moved.to_matrix(), vec3{1.0f, 1.0f, 1.0f}), {12.0f, 2.0f, -3.0f}));
}

TEST_CASE("CameraState default basis is right-handed looking down -Z") {
    const aim::CameraState camera;
    CHECK(veq3(camera.position, {0.0f, 1.7f, 8.0f}));
    CHECK(veq3(camera.forward(), {0.0f, 0.0f, -1.0f}, 1.0e-5f));
    CHECK(veq3(camera.right(), {1.0f, 0.0f, 0.0f}, 1.0e-5f));
    CHECK(veq3(camera.up(), {0.0f, 1.0f, 0.0f}, 1.0e-5f));
    CHECK(veq3(camera.aim_ray().origin, camera.position));
    CHECK(veq3(camera.aim_ray().direction, camera.forward()));

    const mat4 view = camera.view_matrix();
    CHECK(veq3(project_point(view, camera.position), {0.0f, 0.0f, 0.0f}, 1.0e-4f));
    CHECK(veq3(project_point(view, camera.position + camera.forward() * 2.0f), {0.0f, 0.0f, -2.0f},
               1.0e-4f));
    CHECK(veq3(project_point(view, camera.position + camera.right()), {1.0f, 0.0f, 0.0f}, 1.0e-4f));
    CHECK(veq3(project_point(view, camera.position + camera.up()), {0.0f, 1.0f, 0.0f}, 1.0e-4f));
}

TEST_CASE("CameraState yaw pitch basis vectors and orthonormality") {
    aim::CameraState yawed;
    yawed.yaw_rad = radians(90.0f);
    CHECK(veq3(yawed.forward(), {-1.0f, 0.0f, 0.0f}, 1.0e-4f));
    CHECK(veq3(yawed.right(), {0.0f, 0.0f, -1.0f}, 1.0e-4f));
    CHECK(veq3(yawed.up(), {0.0f, 1.0f, 0.0f}, 1.0e-4f));

    aim::CameraState pitched;
    pitched.pitch_rad = radians(90.0f);
    CHECK(veq3(pitched.forward(), {0.0f, 1.0f, 0.0f}, 1.0e-4f));
    CHECK(veq3(pitched.right(), {1.0f, 0.0f, 0.0f}, 1.0e-4f));
    CHECK(veq3(pitched.up(), {0.0f, 0.0f, 1.0f}, 1.0e-4f));

    aim::CameraState arbitrary;
    arbitrary.yaw_rad = 0.7f;
    arbitrary.pitch_rad = -0.3f;
    const vec3 forward = arbitrary.forward();
    const vec3 right = arbitrary.right();
    const vec3 up = arbitrary.up();
    CHECK(feq(dot(forward, right), 0.0f, 1.0e-5f));
    CHECK(feq(dot(forward, up), 0.0f, 1.0e-5f));
    CHECK(feq(dot(right, up), 0.0f, 1.0e-5f));
    CHECK(feq(length(forward), 1.0f, 1.0e-5f));
    CHECK(feq(length(right), 1.0f, 1.0e-5f));
    CHECK(feq(length(up), 1.0f, 1.0e-5f));
    CHECK(veq3(up, cross(right, forward), 1.0e-5f));
    CHECK(veq3(arbitrary.orientation().rotate(vec3{0.0f, 0.0f, -1.0f}), forward, 1.0e-4f));
    CHECK(veq3(arbitrary.aim_ray().direction, forward, 1.0e-5f));
}

TEST_CASE("CameraState infinite reverse-Z projection maps the near plane to depth one") {
    const aim::CameraState camera;
    const vec4 clip = camera.proj_matrix_infinite_reverse_z() *
                      vec4{camera.position + camera.forward() * camera.near_z, 1.0f};
    const vec3 view_point =
        transform_point(camera.view_matrix(), camera.position + camera.forward() * camera.near_z);
    CHECK(feq(view_point.z, -camera.near_z, 1.0e-4f));
    const vec4 clip_view = camera.proj_matrix_infinite_reverse_z() * vec4{view_point, 1.0f};
    CHECK(feq(clip_view.z / clip_view.w, 1.0f, 1.0e-4f));
    CHECK(std::isfinite(clip.z));
}

TEST_CASE("radians_per_mouse_count is exact over a full 360 degree turn") {
    struct Case {
        float cm_per_360;
        float dpi;
    };
    for (const Case test_case : {Case{35.0f, 800.0f}, Case{20.0f, 400.0f}, Case{51.27f, 1600.0f},
                                 Case{12.5f, 3200.0f}, Case{100.0f, 200.0f}}) {
        const float per_count = aim::radians_per_mouse_count(test_case.cm_per_360, test_case.dpi);
        const float counts_per_360 = (test_case.cm_per_360 / aim::kCmPerInch) * test_case.dpi;
        CHECK(feq(per_count * counts_per_360, kTwoPi, 1.0e-4f));
        CHECK(per_count > 0.0f);
    }
    CHECK(feq(aim::radians_per_mouse_count(0.0f, 800.0f), 0.0f));
    CHECK(feq(aim::radians_per_mouse_count(35.0f, 0.0f), 0.0f));
    CHECK(feq(aim::radians_per_mouse_count(-35.0f, 800.0f), 0.0f));
    CHECK(feq(aim::radians_per_mouse_count(35.0f, -800.0f), 0.0f));
    CHECK(aim::radians_per_mouse_count(35.0f, 1600.0f) <
          aim::radians_per_mouse_count(35.0f, 400.0f));
}

TEST_CASE("FOV conversions round-trip across every FovMode") {
    const float aspect_16x9 = 16.0f / 9.0f;

    CHECK(feq(aim::compute_vertical_fov_rad(103.0f, aim::FovMode::Vertical, aspect_16x9),
              radians(103.0f), 1.0e-5f));
    CHECK(feq(aim::compute_vertical_fov_rad(103.0f, aim::FovMode::Vertical, 4.0f / 3.0f),
              radians(103.0f), 1.0e-5f));

    CHECK(
        feq(aim::compute_horizontal_fov_deg(
                aim::compute_vertical_fov_rad(103.0f, aim::FovMode::HorizontalActual, aspect_16x9),
                aspect_16x9),
            103.0f, 1.0e-3f));
    CHECK(feq(aim::compute_horizontal_fov_deg(
                  aim::compute_vertical_fov_rad(103.0f, aim::FovMode::Horizontal16x9, 4.0f / 3.0f),
                  aspect_16x9),
              103.0f, 1.0e-3f));

    const float vertical_16x9_at_43 =
        aim::compute_vertical_fov_rad(103.0f, aim::FovMode::Horizontal16x9, 4.0f / 3.0f);
    const float vertical_16x9_at_21x9 =
        aim::compute_vertical_fov_rad(103.0f, aim::FovMode::Horizontal16x9, 21.0f / 9.0f);
    CHECK(feq(vertical_16x9_at_43, vertical_16x9_at_21x9, 1.0e-6f));

    for (const aim::FovMode mode :
         {aim::FovMode::Horizontal16x9, aim::FovMode::Vertical, aim::FovMode::HorizontalActual}) {
        for (const float aspect : {16.0f / 9.0f, 4.0f / 3.0f, 21.0f / 9.0f}) {
            for (const float input_degrees : {90.0f, 103.0f, 120.0f}) {
                const float vertical = aim::compute_vertical_fov_rad(input_degrees, mode, aspect);
                const float horizontal = aim::compute_horizontal_fov_deg(vertical, aspect);
                const float round_trip = aim::compute_vertical_fov_rad(
                    horizontal, aim::FovMode::HorizontalActual, aspect);
                CHECK(feq(round_trip, vertical, 1.0e-4f));
            }
        }
    }

    CHECK(feq(aim::compute_vertical_fov_rad(10.0f, aim::FovMode::Vertical, aspect_16x9),
              radians(20.0f), 1.0e-5f));
    CHECK(feq(aim::compute_vertical_fov_rad(200.0f, aim::FovMode::Vertical, aspect_16x9),
              radians(160.0f), 1.0e-5f));
    CHECK(feq(aim::compute_horizontal_fov_deg(radians(70.0f), 0.0f),
              aim::compute_horizontal_fov_deg(radians(70.0f), aspect_16x9), 1.0e-5f));
}

TEST_CASE("application config defaults match the contract header") {
    const aim::AppConfig config;
    CHECK(feq(config.aim.cm_per_360, 35.0f));
    CHECK(feq(config.aim.mouse_dpi, 800.0f));
    CHECK(feq(config.aim.fov_degrees, 103.0f));
    CHECK(config.aim.fov_mode == aim::FovMode::Horizontal16x9);
    CHECK(feq(aim::kMaxPitchRad, radians(89.0f), 1.0e-5f));
    CHECK(feq(aim::kCmPerInch, 2.54f));
    CHECK(config.video.width == 0u);
    CHECK(config.video.height == 0u);
    CHECK(config.video.window_mode == aim::WindowMode::BorderlessFullscreen);
    CHECK(config.video.borderless_fullscreen);
    CHECK(config.active_profile == "default");
    CHECK(config.stats_dir == "user_data/stats");
}

TEST_CASE("LiveMetrics accuracy time-on-target and kills-per-minute formulas") {
    aim::LiveMetrics clicking;
    clicking.mode = aim::ScenarioMode::Clicking;
    clicking.shots_fired = 10;
    clicking.shots_hit = 7;
    clicking.kills = 3;
    clicking.time_elapsed_s = 30.0f;
    CHECK(feq(clicking.accuracy_percent(), 70.0f));
    CHECK(feq(clicking.time_on_target_percent(), 0.0f));
    CHECK(feq(clicking.kills_per_minute(), 6.0f));

    aim::LiveMetrics tracking;
    tracking.mode = aim::ScenarioMode::Tracking;
    tracking.shots_fired = 100;
    tracking.shots_hit = 10;
    tracking.tracking_time_on_target_s = 15.0;
    tracking.tracking_total_time_s = 20.0;
    tracking.kills = 2;
    tracking.time_elapsed_s = 60.0f;
    CHECK(feq(tracking.accuracy_percent(), 75.0f));
    CHECK(feq(tracking.time_on_target_percent(), 75.0f));
    CHECK(feq(tracking.kills_per_minute(), 2.0f));

    aim::LiveMetrics tracking_no_time = tracking;
    tracking_no_time.tracking_total_time_s = 0.0;
    tracking_no_time.tracking_time_on_target_s = 0.0;
    CHECK(feq(tracking_no_time.accuracy_percent(), 10.0f));
    CHECK(feq(tracking_no_time.time_on_target_percent(), 0.0f));

    const aim::LiveMetrics empty;
    CHECK(feq(empty.accuracy_percent(), 0.0f));
    CHECK(feq(empty.time_on_target_percent(), 0.0f));
    CHECK(feq(empty.kills_per_minute(), 0.0f));

    aim::LiveMetrics no_elapsed;
    no_elapsed.time_elapsed_s = 0.0f;
    no_elapsed.kills = 5;
    CHECK(feq(no_elapsed.kills_per_minute(), 0.0f));
}

TEST_CASE("RunSummary defaults are a zeroed clicking run") {
    const aim::RunSummary run;
    CHECK(run.scenario_id.empty());
    CHECK(run.mode == aim::ScenarioMode::Clicking);
    CHECK(run.epoch_seconds == 0ULL);
    CHECK(feq(static_cast<float>(run.final_score), 0.0f));
    CHECK_FALSE(run.completed_full_duration);
}

TEST_CASE("Content catalog arena and weapon lookups round-trip consistently") {
    CHECK(aim::is_valid_arena_selection(aim::kAutoArenaId));
    CHECK_FALSE(aim::is_valid_arena_selection("nonexistent_arena"));

    for (const aim::ArenaSpecInfo& spec : aim::kArenaCatalog) {
        CHECK(aim::is_valid_arena_selection(spec.id));
        REQUIRE(aim::find_arena_spec(spec.id) == &spec);
        CHECK(&aim::arena_spec_or_default(spec.id) == &spec);
        const std::string asset_path = std::string("models/") + spec.glb_filename;
        CHECK(aim::arena_id_from_asset_path(asset_path) == spec.id);
        const aim::EnvironmentLighting lighting = spec.build_lighting();
        CHECK(lighting.point_lights.size() == spec.point_light_count);
    }

    CHECK(std::string_view(aim::arena_spec_or_default("unknown").id) == aim::kDefaultArenaId);
    CHECK(aim::arena_id_from_asset_path("models/unknown_map.glb") == aim::kDefaultArenaId);
    CHECK(aim::arena_spec_or_default("minimal").uses_procedural_grid("ArenaWallMat"));
    CHECK(aim::arena_spec_or_default("minimal").uses_procedural_grid("ArenaFloorMat"));
    CHECK(aim::arena_spec_or_default("cyber_lab").uses_procedural_grid("ArenaFloorMat"));
    CHECK_FALSE(aim::arena_spec_or_default("cyber_lab").uses_procedural_grid("ArenaWallMat"));
    CHECK_FALSE(aim::arena_spec_or_default("shooting_range").uses_procedural_grid("ArenaFloorMat"));

    CHECK_FALSE(aim::is_valid_weapon_id("none"));
    CHECK_FALSE(aim::is_valid_weapon_id("unknown_weapon"));
    for (const aim::WeaponSpecInfo& spec : aim::kWeaponCatalog) {
        CHECK(aim::is_valid_weapon_id(spec.id));
        REQUIRE(aim::find_weapon_spec(spec.id) == &spec);
        CHECK(&aim::weapon_spec_or_default(spec.id) == &spec);
        CHECK(spec.scale > 0.0f);
    }
    CHECK(std::string_view(aim::weapon_spec_or_default("unknown").id) == aim::kDefaultWeaponId);

    CHECK(aim::window_mode_label(aim::WindowMode::Windowed) == "Windowed");
    CHECK(aim::window_mode_label(aim::WindowMode::BorderlessFullscreen) == "Windowed Fullscreen");
    CHECK(aim::window_mode_label(aim::WindowMode::ExclusiveFullscreen) == "Fullscreen");
}
