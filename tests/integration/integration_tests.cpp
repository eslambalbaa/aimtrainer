#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "core/i_assets.hpp"
#include "core/i_audio.hpp"
#include "core/i_movement.hpp"
#include "core/i_scenario.hpp"
#include "core/i_simulation.hpp"
#include "core/i_stats.hpp"

#include "config_io.hpp"
#include "frame_pacer.hpp"

#include <doctest/doctest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace aim;

namespace {

std::filesystem::path repo_root() {
    return std::filesystem::path(AIMTRAINER_SOURCE_DIR);
}

std::filesystem::path temp_dir(std::string_view name) {
    const std::filesystem::path dir =
        std::filesystem::path(AIMTRAINER_BINARY_DIR) / "integration_tmp" / std::string(name);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

} // namespace

TEST_CASE("AppConfig JSON persistence round-trip, missing defaults, and malformed fallback") {
    const std::filesystem::path dir = temp_dir("config_io");
    const std::filesystem::path cfg_path = dir / "config.json";

    // Missing file returns default config with ok status.
    AppConfig loaded;
    REQUIRE(app::load_app_config(cfg_path, loaded).ok());
    CHECK(static_cast<double>(loaded.aim.cm_per_360) == doctest::Approx(35.0));

    // Customize and save -> round-trip.
    AppConfig custom;
    custom.aim.cm_per_360 = 28.5f;
    custom.aim.mouse_dpi = 1600.0f;
    custom.aim.fov_degrees = 106.0f;
    custom.aim.fov_mode = FovMode::Vertical;
    custom.aim.invert_y = true;
    custom.crosshair.style = CrosshairStyle::CrossDot;
    custom.crosshair.size_px = 9.0f;
    custom.video.width = 1600u;
    custom.video.height = 900u;
    custom.video.window_mode = WindowMode::ExclusiveFullscreen;
    custom.video.present_mode = PresentMode::Mailbox;
    custom.video.max_fps = 360;
    custom.video.viewmodel_enabled = true;
    custom.audio.master_volume = 0.65f;
    custom.audio.muted = true;

    REQUIRE(app::save_app_config(cfg_path, custom).ok());

    AppConfig roundtrip;
    REQUIRE(app::load_app_config(cfg_path, roundtrip).ok());
    CHECK(static_cast<double>(roundtrip.aim.cm_per_360) == doctest::Approx(28.5));
    CHECK(static_cast<double>(roundtrip.aim.mouse_dpi) == doctest::Approx(1600.0));
    CHECK(roundtrip.aim.fov_mode == FovMode::Vertical);
    CHECK(roundtrip.aim.invert_y);
    CHECK(roundtrip.crosshair.style == CrosshairStyle::CrossDot);
    CHECK(roundtrip.video.width == 1600u);
    CHECK(roundtrip.video.height == 900u);
    CHECK(roundtrip.video.window_mode == WindowMode::ExclusiveFullscreen);
    CHECK(!roundtrip.video.borderless_fullscreen);
    CHECK(roundtrip.video.present_mode == PresentMode::Mailbox);
    CHECK(roundtrip.video.max_fps == 360u);
    CHECK(roundtrip.video.viewmodel_enabled);
    CHECK(static_cast<double>(roundtrip.audio.master_volume) == doctest::Approx(0.65));
    CHECK(roundtrip.audio.muted);

    // Legacy config containing only borderless_fullscreen maps to WindowMode cleanly.
    {
        std::ofstream legacy(cfg_path, std::ios::trunc);
        legacy << R"({"video":{"width":0,"height":0,"borderless_fullscreen":true}})";
    }
    AppConfig legacy_loaded;
    REQUIRE(app::load_app_config(cfg_path, legacy_loaded).ok());
    CHECK(legacy_loaded.video.width == 0u);
    CHECK(legacy_loaded.video.height == 0u);
    CHECK(legacy_loaded.video.window_mode == WindowMode::BorderlessFullscreen);
    CHECK(legacy_loaded.video.borderless_fullscreen);

    // Corrupted JSON falls back safely to defaults and reports ParseError.
    {
        std::ofstream bad(cfg_path, std::ios::trunc);
        bad << "{ broken json";
    }
    AppConfig fallback;
    const Status bad_st = app::load_app_config(cfg_path, fallback);
    CHECK(!bad_st.ok());
    CHECK(bad_st.code() == ErrorCode::ParseError);
    CHECK(static_cast<double>(fallback.aim.cm_per_360) == doctest::Approx(35.0));
}

TEST_CASE("End-to-end headless pipeline: scenarios + assets + simulation + audio + stats") {
    const std::filesystem::path root = repo_root();
    const std::filesystem::path stats_dir = temp_dir("e2e_stats");

    // 1. Load repository scenarios and starter GLB assets.
    auto repo = create_scenario_repository();
    REQUIRE(repo->initialize(root / "scenarios", root / "playlists").ok());
    auto gridshot_res = repo->find_scenario("gridshot");
    REQUIRE(gridshot_res.ok());
    ScenarioDefinition drill = gridshot_res.value();
    drill.countdown_seconds = 0.2f;
    drill.duration_seconds = 0.8f;

    auto loader = create_asset_loader();
    auto arena_glb = loader->load_glb(root / "assets" / "models" / "arena_minimal.glb");
    REQUIRE(arena_glb.ok());
    CHECK(!arena_glb.value().meshes.empty());
    auto bot_glb = loader->load_glb(root / "assets" / "models" / "target_bot.glb");
    REQUIRE(bot_glb.ok());
    CHECK(!bot_glb.value().combined_collision.indices.empty());

    // 2. Wire movement registry, simulation, headless audio, and stats store.
    auto movements = create_default_movement_registry();
    auto sim = create_simulation();
    REQUIRE(sim->initialize(*movements).ok());
    sim->register_collision_mesh("models/target_bot.glb", MeshHandle{1},
                                 bot_glb.value().combined_collision);

    auto audio = create_audio_engine();
    REQUIRE(audio->initialize(AudioConfig{}).ok());

    auto stats = create_stats_store();
    REQUIRE(stats->initialize(stats_dir).ok());

    AimConfig aim_cfg;
    REQUIRE(sim->load_scenario(drill, aim_cfg, 2026).ok());
    sim->start_run();

    // 3. Step through countdown, aim directly at first target, fire shots, and complete run.
    FrameTiming timing;
    timing.dt_seconds = 0.05;
    std::vector<SimEvent> events;
    bool completed = false;
    bool hit_registered = false;

    for (int step_idx = 0; step_idx < 40 && !completed; ++step_idx) {
        InputSnapshot in;
        if (sim->metrics().phase == RunPhase::Active && !sim->targets().empty() &&
            !hit_registered) {
            const math::vec3 dir =
                math::normalize(sim->targets().front().transform.position - sim->camera().position);
            const float desired_yaw = std::atan2(-dir.x, -dir.z);
            const float desired_pitch = std::asin(math::clamp(dir.y, -1.0f, 1.0f));
            const float rad_per_cnt =
                radians_per_mouse_count(aim_cfg.cm_per_360, aim_cfg.mouse_dpi);
            in.mouse_dx = (sim->camera().yaw_rad - desired_yaw) / rad_per_cnt;
            in.mouse_dy = -(desired_pitch - sim->camera().pitch_rad) / rad_per_cnt;
            in.mouse_pressed[static_cast<std::size_t>(MouseButton::Left)] = true;
            in.mouse_down[static_cast<std::size_t>(MouseButton::Left)] = true;
        }

        sim->step(timing, in, events);
        audio->handle_sim_events(events);

        for (const SimEvent& ev : events) {
            if (ev.type == SimEvent::Type::TargetKilled) {
                hit_registered = true;
            }
            if (ev.type == SimEvent::Type::RunCompleted) {
                completed = true;
            }
        }
    }

    CHECK(hit_registered);
    CHECK(completed);
    REQUIRE(sim->last_run_summary().has_value());
    CHECK(sim->last_run_summary()->kills >= 1u);
    CHECK(sim->last_run_summary()->final_score > 0.0);

    // 4. Persist run summary to IStatsStore and verify aggregates.
    REQUIRE(stats->record_run(*sim->last_run_summary()).ok());
    const ScenarioAggregateStats agg = stats->aggregate_for_scenario("gridshot");
    CHECK(agg.total_runs == 1u);
    CHECK(agg.best_score == doctest::Approx(sim->last_run_summary()->final_score));

    audio->shutdown();
}

TEST_CASE("FramePacer enforces target FPS caps, preserves 30 FPS floor, and leaves 0 uncapped") {
    app::FramePacer pacer;
    using Clock = app::FramePacer::Clock;

    // Uncapped (max_fps == 0) returns immediately.
    {
        const auto t0 = Clock::now();
        for (int i = 0; i < 20; ++i) {
            pacer.pace(Clock::now(), 0u);
        }
        const double elapsed_ms =
            std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        CHECK(elapsed_ms < 10.0);
    }

    // Floor clamping: values below 30 clamp to 30 FPS (~33.33 ms per frame).
    {
        pacer.reset();
        constexpr int kFrames = 6;
        const auto t0 = Clock::now();
        for (int i = 0; i < kFrames; ++i) {
            const auto frame_start = Clock::now();
            pacer.pace(frame_start, 10u);
        }
        const double elapsed_s = std::chrono::duration<double>(Clock::now() - t0).count();
        const double avg_fps = static_cast<double>(kFrames) / elapsed_s;
        CHECK(avg_fps >= 26.0);
        CHECK(avg_fps <= 34.0);
    }

    // Capped targets hold accurately instead of snapping to ~60 FPS.
    constexpr std::array<std::uint32_t, 5> kTargets{120u, 144u, 240u, 360u, 500u};
    for (std::uint32_t target : kTargets) {
        pacer.reset();
        const int frames = target <= 144u ? 24 : 48;
        const auto t0 = Clock::now();
        for (int i = 0; i < frames; ++i) {
            const auto frame_start = Clock::now();
            pacer.pace(frame_start, target);
        }
        const double elapsed_s = std::chrono::duration<double>(Clock::now() - t0).count();
        const double avg_fps = static_cast<double>(frames) / elapsed_s;
        INFO("target_fps=" << target << " measured_fps=" << avg_fps);
        CHECK(avg_fps > 65.0);
        CHECK(avg_fps >= static_cast<double>(target) * 0.90);
        CHECK(avg_fps <= static_cast<double>(target) * 1.10);
    }

    // Config round-trip with various max_fps values never forces PresentMode to Fifo.
    const std::filesystem::path dir = temp_dir("config_present_mode");
    const std::filesystem::path cfg_path = dir / "config.json";
    for (PresentMode pm : {PresentMode::Immediate, PresentMode::Mailbox}) {
        for (std::uint32_t fps : {0u, 120u, 144u, 240u, 360u, 500u}) {
            AppConfig cfg;
            cfg.video.present_mode = pm;
            cfg.video.max_fps = fps;
            REQUIRE(app::save_app_config(cfg_path, cfg).ok());
            AppConfig reloaded;
            REQUIRE(app::load_app_config(cfg_path, reloaded).ok());
            CHECK(reloaded.video.present_mode == pm);
            CHECK(reloaded.video.max_fps == fps);
        }
    }
}
