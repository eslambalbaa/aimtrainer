#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "core/i_stats.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

std::filesystem::path fresh_dir(std::string_view subdir) {
    const std::filesystem::path dir =
        std::filesystem::path(AIM_STATS_TEST_TMP_ROOT) / std::string(subdir);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

aim::RunSummary make_run(std::string_view scenario_id, std::uint64_t epoch_seconds,
                         double final_score, float accuracy_percent, float average_ttk_ms,
                         std::uint32_t kills) {
    aim::RunSummary run;
    run.scenario_id = std::string(scenario_id);
    run.scenario_name = "Scenario " + std::string(scenario_id);
    run.mode = aim::ScenarioMode::Clicking;
    run.epoch_seconds = epoch_seconds;
    run.final_score = final_score;
    run.accuracy_percent = accuracy_percent;
    run.time_on_target_percent = accuracy_percent * 0.5f;
    run.shots_fired = 20;
    run.shots_hit = 10;
    run.kills = kills;
    run.average_ttk_ms = average_ttk_ms;
    run.duration_seconds = 60.0f;
    run.cm_per_360 = 35.0f;
    run.fov_degrees = 103.0f;
    run.completed_full_duration = true;
    return run;
}

bool approx_eq(double actual, double expected, double tolerance = 1.0e-4) {
    return std::fabs(actual - expected) <= tolerance;
}

bool approx_eq(float actual, double expected, double tolerance = 1.0e-4) {
    return std::fabs(static_cast<double>(actual) - expected) <= tolerance;
}

std::vector<std::uint64_t> epochs_of(const std::vector<aim::RunSummary>& runs) {
    std::vector<std::uint64_t> epochs;
    epochs.reserve(runs.size());
    for (const aim::RunSummary& run : runs) {
        epochs.push_back(run.epoch_seconds);
    }
    return epochs;
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream contents;
    contents << in.rdbuf();
    return contents.str();
}

} // namespace

TEST_CASE("stats store round-trips runs across re-initialization") {
    const std::filesystem::path dir = fresh_dir("round_trip");
    const aim::RunSummary first = make_run("gridshot", 1700000001ULL, 1234.5, 82.5f, 240.0f, 9);
    aim::RunSummary second = make_run("gridshot", 1700000061ULL, 1500.25, 90.0f, 210.0f, 11);
    second.mode = aim::ScenarioMode::Tracking;

    {
        std::unique_ptr<aim::IStatsStore> store = aim::create_stats_store();
        REQUIRE(store->initialize(dir).ok());
        REQUIRE(store->record_run(first).ok());
        REQUIRE(store->record_run(second).ok());
        CHECK(store->query_recent_runs().size() == std::size_t{2});
    }

    REQUIRE(std::filesystem::exists(dir / "runs.jsonl"));
    const std::string log = read_file(dir / "runs.jsonl");
    CHECK(log.find('\n') != std::string::npos);
    CHECK(log.find("1700000001") != std::string::npos);

    std::unique_ptr<aim::IStatsStore> reopened = aim::create_stats_store();
    REQUIRE(reopened->initialize(dir).ok());
    const std::vector<aim::RunSummary> runs = reopened->query_recent_runs();
    REQUIRE(runs.size() == std::size_t{2});
    CHECK(runs[0].epoch_seconds == 1700000061ULL);
    CHECK(runs[0].scenario_id == "gridshot");
    CHECK(runs[0].mode == aim::ScenarioMode::Tracking);
    CHECK(approx_eq(runs[0].final_score, 1500.25));
    CHECK(approx_eq(runs[0].accuracy_percent, 90.0));
    CHECK(approx_eq(runs[0].average_ttk_ms, 210.0));
    CHECK(runs[0].kills == 11u);
    CHECK(runs[0].completed_full_duration);
    CHECK(runs[1].epoch_seconds == 1700000001ULL);
    CHECK(approx_eq(runs[1].final_score, 1234.5));
}

TEST_CASE("stats store requires initialization and creates the storage directory") {
    const std::filesystem::path parent = fresh_dir("create_dir");
    const std::filesystem::path dir = parent / "nested" / "stats";
    std::unique_ptr<aim::IStatsStore> store = aim::create_stats_store();
    CHECK_FALSE(store->record_run(make_run("gridshot", 1ULL, 1.0, 1.0f, 1.0f, 1)).ok());
    CHECK(store->query_recent_runs().empty());

    REQUIRE(store->initialize(dir).ok());
    CHECK(std::filesystem::is_directory(dir));
    REQUIRE(store->record_run(make_run("gridshot", 1ULL, 1.0, 1.0f, 1.0f, 1)).ok());
    CHECK(store->query_recent_runs().size() == std::size_t{1});
}

TEST_CASE("stats store skips corrupt lines without losing valid runs") {
    const std::filesystem::path dir = fresh_dir("corrupt_lines");
    {
        std::unique_ptr<aim::IStatsStore> store = aim::create_stats_store();
        REQUIRE(store->initialize(dir).ok());
        REQUIRE(store->record_run(make_run("gridshot", 100ULL, 10.0, 50.0f, 300.0f, 2)).ok());
        REQUIRE(store->record_run(make_run("gridshot", 200ULL, 20.0, 60.0f, 250.0f, 3)).ok());
    }

    {
        std::ofstream corrupt(dir / "runs.jsonl", std::ios::binary | std::ios::app);
        corrupt << "{not json\n";
        corrupt << "[]\n";
        corrupt << "{\"scenario_id\":123}\n";
        corrupt << "\n";
        corrupt << "{\"epoch_seconds\":300,\"scenario_id\":\"gridshot\"";
    }

    std::unique_ptr<aim::IStatsStore> reopened = aim::create_stats_store();
    REQUIRE(reopened->initialize(dir).ok());
    const std::vector<aim::RunSummary> runs = reopened->query_recent_runs();
    REQUIRE(runs.size() == std::size_t{2});
    CHECK(runs[0].epoch_seconds == 200ULL);
    CHECK(runs[1].epoch_seconds == 100ULL);
}

TEST_CASE("stats store aggregates high score averages and best ttk") {
    const std::filesystem::path dir = fresh_dir("aggregate");
    std::unique_ptr<aim::IStatsStore> store = aim::create_stats_store();
    REQUIRE(store->initialize(dir).ok());
    REQUIRE(store->record_run(make_run("gridshot", 1ULL, 100.0, 50.0f, 300.0f, 5)).ok());
    REQUIRE(store->record_run(make_run("gridshot", 2ULL, 250.0, 80.0f, 200.0f, 2)).ok());
    REQUIRE(store->record_run(make_run("gridshot", 3ULL, 150.0, 65.0f, 0.0f, 0)).ok());
    REQUIRE(store->record_run(make_run("other", 4ULL, 9999.0, 99.0f, 10.0f, 9)).ok());

    const aim::ScenarioAggregateStats aggregate = store->aggregate_for_scenario("gridshot");
    CHECK(aggregate.scenario_id == "gridshot");
    CHECK(aggregate.total_runs == 3u);
    CHECK(approx_eq(aggregate.best_score, 250.0));
    CHECK(approx_eq(aggregate.average_score, 500.0 / 3.0));
    CHECK(approx_eq(aggregate.best_accuracy_percent, 80.0));
    CHECK(approx_eq(aggregate.average_accuracy_percent, 65.0));
    CHECK(approx_eq(aggregate.best_ttk_ms, 200.0));
    REQUIRE(aggregate.last_run.has_value());
    CHECK(aggregate.last_run->epoch_seconds == 3ULL);

    const aim::ScenarioAggregateStats missing = store->aggregate_for_scenario("absent");
    CHECK(missing.scenario_id == "absent");
    CHECK(missing.total_runs == 0u);
    CHECK(approx_eq(missing.best_score, 0.0));
    CHECK_FALSE(missing.last_run.has_value());
}

TEST_CASE("stats store query slicing preserves documented ordering") {
    const std::filesystem::path dir = fresh_dir("slicing");
    std::unique_ptr<aim::IStatsStore> store = aim::create_stats_store();
    REQUIRE(store->initialize(dir).ok());
    for (std::uint64_t epoch = 1; epoch <= 5; ++epoch) {
        REQUIRE(store
                    ->record_run(make_run("gridshot", epoch, static_cast<double>(epoch) * 10.0,
                                          50.0f, 100.0f, 1))
                    .ok());
        if (epoch == 3) {
            REQUIRE(store->record_run(make_run("other", 30ULL, 1.0, 1.0f, 1.0f, 1)).ok());
        }
    }

    CHECK(epochs_of(store->query_runs("gridshot")) ==
          std::vector<std::uint64_t>{1ULL, 2ULL, 3ULL, 4ULL, 5ULL});
    CHECK(epochs_of(store->query_runs("gridshot", 3)) ==
          std::vector<std::uint64_t>{3ULL, 4ULL, 5ULL});
    CHECK(store->query_runs("gridshot", 0).empty());
    CHECK(epochs_of(store->query_recent_runs(2)) == std::vector<std::uint64_t>{5ULL, 4ULL});
    CHECK(epochs_of(store->query_recent_runs(4)) ==
          std::vector<std::uint64_t>{5ULL, 4ULL, 30ULL, 3ULL});
    CHECK(store->query_recent_runs(0).empty());
}

TEST_CASE("stats store exports RFC4180-escaped CSV") {
    const std::filesystem::path dir = fresh_dir("csv_export");
    std::unique_ptr<aim::IStatsStore> store = aim::create_stats_store();
    REQUIRE(store->initialize(dir).ok());

    aim::RunSummary tricky = make_run("grid,shot", 1700000000ULL, 42.5, 75.0f, 180.0f, 4);
    tricky.scenario_name = "Aim, \"Pro\" Trainer";
    tricky.mode = aim::ScenarioMode::Switching;
    REQUIRE(store->record_run(tricky).ok());
    aim::RunSummary newline_run = make_run("grid,shot", 1700000060ULL, 43.5, 76.0f, 170.0f, 5);
    newline_run.scenario_name = "Line\nBreak";
    REQUIRE(store->record_run(newline_run).ok());

    const std::filesystem::path csv_path = dir / "export.csv";
    REQUIRE(store->export_csv(csv_path).ok());
    const std::string csv = read_file(csv_path);

    const std::string expected_header =
        "epoch_seconds,scenario_id,scenario_name,mode,final_score,accuracy_percent,"
        "time_on_target_percent,shots_fired,shots_hit,kills,average_ttk_ms,duration_seconds,"
        "cm_per_360,fov_degrees,completed_full_duration";
    CHECK(csv.rfind(expected_header + "\n", 0) == 0u);
    CHECK(csv.find("\"grid,shot\"") != std::string::npos);
    CHECK(csv.find("\"Aim, \"\"Pro\"\" Trainer\"") != std::string::npos);
    CHECK(csv.find("\"Line\nBreak\"") != std::string::npos);
    CHECK(csv.find(",Switching,42.5,75,") != std::string::npos);
    CHECK(csv.find(",true\n") != std::string::npos);
}

TEST_CASE("stats store rejects invalid, non-finite, and inconsistent run summaries") {
    const std::filesystem::path dir = fresh_dir("validation");
    std::unique_ptr<aim::IStatsStore> store = aim::create_stats_store();
    REQUIRE(store->initialize(dir).ok());

    aim::RunSummary nan_score = make_run("gridshot", 10ULL, 100.0, 50.0f, 100.0f, 1);
    nan_score.final_score = std::numeric_limits<double>::quiet_NaN();
    CHECK(store->record_run(nan_score).code() == aim::ErrorCode::ValidationFailed);

    aim::RunSummary neg_score = make_run("gridshot", 11ULL, -5.0, 50.0f, 100.0f, 1);
    CHECK(store->record_run(neg_score).code() == aim::ErrorCode::ValidationFailed);

    aim::RunSummary bad_hits = make_run("gridshot", 12ULL, 100.0, 50.0f, 100.0f, 1);
    bad_hits.shots_fired = 5;
    bad_hits.shots_hit = 10;
    CHECK(store->record_run(bad_hits).code() == aim::ErrorCode::ValidationFailed);

    aim::RunSummary empty_id = make_run("", 13ULL, 100.0, 50.0f, 100.0f, 1);
    CHECK(store->record_run(empty_id).code() == aim::ErrorCode::ValidationFailed);

    CHECK(store->query_recent_runs().empty());
}
