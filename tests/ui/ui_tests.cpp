#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-W#warnings"
#endif
#include <doctest/doctest.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

#include "core/i_ui.hpp"

#include "ui_helpers.hpp"

#include <cmath>
#include <vector>

using namespace aim;
using namespace aim::ui;

TEST_CASE("Scenario search and mode filtering") {
    ScenarioDefinition gridshot;
    gridshot.id = "gridshot";
    gridshot.name = "Gridshot Ultimate";
    gridshot.description = "Classic 4x4 static clicking speed drill";
    gridshot.mode = ScenarioMode::Clicking;
    gridshot.tags = {"flick", "speed", "static"};

    ScenarioDefinition strafes;
    strafes.id = "fast_strafes";
    strafes.name = "Fast Strafes";
    strafes.description = "Reactive horizontal strafe tracking";
    strafes.mode = ScenarioMode::Tracking;
    strafes.tags = {"reactive", "strafe"};

    CHECK(matches_scenario_filter(gridshot, "", std::nullopt));
    CHECK(matches_scenario_filter(gridshot, "GRID", std::nullopt));
    CHECK(matches_scenario_filter(gridshot, "flick", ScenarioMode::Clicking));
    CHECK(!matches_scenario_filter(gridshot, "flick", ScenarioMode::Tracking));
    CHECK(matches_scenario_filter(strafes, "REACTIVE", ScenarioMode::Tracking));
    CHECK(!matches_scenario_filter(strafes, "gridshot", std::nullopt));
}

TEST_CASE("Vector crosshair and hitmarker segment geometry") {
    CrosshairConfig cfg;
    cfg.style = CrosshairStyle::Cross;
    cfg.size_px = 8.0f;
    cfg.gap_px = 4.0f;

    const math::vec2 center{960.0f, 540.0f};
    const auto segs = compute_crosshair_segments(center, cfg);
    REQUIRE(segs.size() == 4u);

    // Left arm: [948, 956] at y=540
    CHECK(segs[0].a.x == doctest::Approx(948.0));
    CHECK(segs[0].b.x == doctest::Approx(956.0));
    CHECK(segs[0].a.y == doctest::Approx(540.0));
    // Right arm: [964, 972] at y=540
    CHECK(segs[1].a.x == doctest::Approx(964.0));
    CHECK(segs[1].b.x == doctest::Approx(972.0));

    cfg.style = CrosshairStyle::Dot;
    CHECK(compute_crosshair_segments(center, cfg).empty());

    const auto hm = compute_hitmarker_segments(center, 4.0f, 10.0f);
    CHECK(hm[0].a.x == doctest::Approx(950.0));
    CHECK(hm[0].a.y == doctest::Approx(530.0));
    CHECK(hm[3].b.x == doctest::Approx(970.0));
    CHECK(hm[3].b.y == doctest::Approx(550.0));
}

TEST_CASE("Sparkline normalization and frametime history") {
    const std::vector<float> empty_vals;
    CHECK(normalize_sparkline(empty_vals).normalized_y.empty());

    const std::vector<float> flat{500.0f, 500.0f, 500.0f};
    const auto flat_s = normalize_sparkline(flat);
    REQUIRE(flat_s.normalized_y.size() == 3u);
    CHECK(static_cast<double>(flat_s.normalized_y[1]) == doctest::Approx(0.5));

    const std::vector<float> ramp{100.0f, 200.0f, 300.0f};
    const auto ramp_s = normalize_sparkline(ramp);
    REQUIRE(ramp_s.normalized_y.size() == 3u);
    CHECK(static_cast<double>(ramp_s.normalized_y[0]) == doctest::Approx(0.0));
    CHECK(static_cast<double>(ramp_s.normalized_y[1]) == doctest::Approx(0.5));
    CHECK(static_cast<double>(ramp_s.normalized_y[2]) == doctest::Approx(1.0));

    FrameTimeHistory hist;
    for (int i = 1; i <= 200; ++i) {
        hist.push(static_cast<float>(i));
    }
    CHECK(hist.count() == FrameTimeHistory::kCapacity);
    const auto ordered = hist.ordered_samples();
    REQUIRE(ordered.size() == FrameTimeHistory::kCapacity);
    CHECK(static_cast<double>(ordered.front()) == doctest::Approx(21.0));
    CHECK(static_cast<double>(ordered.back()) == doctest::Approx(200.0));
}

TEST_CASE("Timer formatting and aim sensitivity helper readouts") {
    CHECK(format_timer_mmss(65.4f) == "01:05.4");
    CHECK(format_timer_mmss(-2.0f) == "00:00.0");

    const float deg_per_cnt = degrees_per_mouse_count(36.0f, 800.0f);
    const float counts_360 = (36.0f / kCmPerInch) * 800.0f;
    CHECK(static_cast<double>(deg_per_cnt * counts_360) == doctest::Approx(360.0).epsilon(1.0e-4));
    CHECK(mode_label(ScenarioMode::Clicking) == "Clicking");
    CHECK(mode_label(ScenarioMode::Tracking) == "Tracking");
    CHECK(mode_label(ScenarioMode::Switching) == "Switching");
    CHECK(fov_mode_label(FovMode::Horizontal16x9) == "Horizontal (16:9)");
    CHECK(present_mode_label(PresentMode::Immediate) == "Immediate (Uncapped / Lowest Latency)");
    CHECK(window_mode_label(WindowMode::Windowed) == "Windowed");
    CHECK(window_mode_label(WindowMode::BorderlessFullscreen) == "Windowed Fullscreen");
    CHECK(window_mode_label(WindowMode::ExclusiveFullscreen) == "Fullscreen");
}
