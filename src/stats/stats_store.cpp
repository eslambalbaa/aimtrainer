#include "stats_store.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace aim {
namespace {

constexpr const char* kRunsFileName = "runs.jsonl";
constexpr const char* kCsvHeader =
    "epoch_seconds,scenario_id,scenario_name,mode,final_score,accuracy_percent,"
    "time_on_target_percent,shots_fired,shots_hit,kills,average_ttk_ms,duration_seconds,"
    "cm_per_360,fov_degrees,completed_full_duration";

std::string_view mode_name(ScenarioMode mode) noexcept {
    switch (mode) {
    case ScenarioMode::Clicking:
        return "Clicking";
    case ScenarioMode::Tracking:
        return "Tracking";
    case ScenarioMode::Switching:
        return "Switching";
    }
    return "Clicking";
}

ScenarioMode parse_mode(const nlohmann::json& value) {
    if (value.is_string()) {
        const std::string name = value.get<std::string>();
        if (name == "Clicking") {
            return ScenarioMode::Clicking;
        }
        if (name == "Tracking") {
            return ScenarioMode::Tracking;
        }
        if (name == "Switching") {
            return ScenarioMode::Switching;
        }
        throw std::runtime_error("unknown scenario mode: " + name);
    }
    if (value.is_number_integer() || value.is_number_unsigned()) {
        const auto raw = value.get<std::int64_t>();
        if (raw == static_cast<std::int64_t>(ScenarioMode::Clicking)) {
            return ScenarioMode::Clicking;
        }
        if (raw == static_cast<std::int64_t>(ScenarioMode::Tracking)) {
            return ScenarioMode::Tracking;
        }
        if (raw == static_cast<std::int64_t>(ScenarioMode::Switching)) {
            return ScenarioMode::Switching;
        }
    }
    throw std::runtime_error("invalid scenario mode value");
}

nlohmann::json run_to_json(const RunSummary& run) {
    nlohmann::json obj;
    obj["epoch_seconds"] = run.epoch_seconds;
    obj["scenario_id"] = run.scenario_id;
    obj["scenario_name"] = run.scenario_name;
    obj["mode"] = std::string(mode_name(run.mode));
    obj["final_score"] = run.final_score;
    obj["accuracy_percent"] = run.accuracy_percent;
    obj["time_on_target_percent"] = run.time_on_target_percent;
    obj["shots_fired"] = run.shots_fired;
    obj["shots_hit"] = run.shots_hit;
    obj["kills"] = run.kills;
    obj["average_ttk_ms"] = run.average_ttk_ms;
    obj["duration_seconds"] = run.duration_seconds;
    obj["cm_per_360"] = run.cm_per_360;
    obj["fov_degrees"] = run.fov_degrees;
    obj["completed_full_duration"] = run.completed_full_duration;
    return obj;
}

RunSummary run_from_json(const nlohmann::json& obj) {
    if (!obj.is_object()) {
        throw std::runtime_error("run record is not a JSON object");
    }
    RunSummary run;
    run.epoch_seconds = obj.at("epoch_seconds").get<std::uint64_t>();
    run.scenario_id = obj.at("scenario_id").get<std::string>();
    run.scenario_name = obj.at("scenario_name").get<std::string>();
    run.mode = parse_mode(obj.at("mode"));
    run.final_score = obj.at("final_score").get<double>();
    run.accuracy_percent = obj.at("accuracy_percent").get<float>();
    run.time_on_target_percent = obj.at("time_on_target_percent").get<float>();
    run.shots_fired = obj.at("shots_fired").get<std::uint32_t>();
    run.shots_hit = obj.at("shots_hit").get<std::uint32_t>();
    run.kills = obj.at("kills").get<std::uint32_t>();
    run.average_ttk_ms = obj.at("average_ttk_ms").get<float>();
    run.duration_seconds = obj.at("duration_seconds").get<float>();
    run.cm_per_360 = obj.at("cm_per_360").get<float>();
    run.fov_degrees = obj.at("fov_degrees").get<float>();
    run.completed_full_duration = obj.at("completed_full_duration").get<bool>();
    if (!std::isfinite(run.final_score) || !std::isfinite(run.accuracy_percent) ||
        !std::isfinite(run.time_on_target_percent) || !std::isfinite(run.average_ttk_ms) ||
        !std::isfinite(run.duration_seconds) || !std::isfinite(run.cm_per_360) ||
        !std::isfinite(run.fov_degrees)) {
        throw std::runtime_error("run record contains non-finite numeric values");
    }
    return run;
}

std::string csv_escape(std::string_view field) {
    if (field.find_first_of(",\"\r\n") == std::string_view::npos) {
        return std::string(field);
    }
    std::string out;
    out.reserve(field.size() + 2);
    out.push_back('"');
    for (const char ch : field) {
        if (ch == '"') {
            out.push_back('"');
            out.push_back('"');
        } else {
            out.push_back(ch);
        }
    }
    out.push_back('"');
    return out;
}

template <typename T> std::string format_number(T value) {
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    if (result.ec != std::errc{}) {
        return {};
    }
    return std::string(buffer.data(), result.ptr);
}

Status validate_run_summary(const RunSummary& run) {
    if (run.scenario_id.empty()) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary scenario_id must not be empty");
    }
    if (!std::isfinite(run.final_score) || run.final_score < 0.0) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary final_score must be finite and >= 0");
    }
    if (!std::isfinite(run.accuracy_percent) || run.accuracy_percent < 0.0f ||
        run.accuracy_percent > 100.0f) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary accuracy_percent must be finite and in [0, 100]");
    }
    if (!std::isfinite(run.time_on_target_percent) || run.time_on_target_percent < 0.0f ||
        run.time_on_target_percent > 100.0f) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary time_on_target_percent must be finite and in [0, 100]");
    }
    if (!std::isfinite(run.average_ttk_ms) || run.average_ttk_ms < 0.0f) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary average_ttk_ms must be finite and >= 0");
    }
    if (!std::isfinite(run.duration_seconds) || run.duration_seconds < 0.0f) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary duration_seconds must be finite and >= 0");
    }
    if (!std::isfinite(run.cm_per_360) || run.cm_per_360 < 0.0f) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary cm_per_360 must be finite and >= 0");
    }
    if (!std::isfinite(run.fov_degrees) || run.fov_degrees < 0.0f) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary fov_degrees must be finite and >= 0");
    }
    if (run.shots_hit > run.shots_fired) {
        return Status::error(ErrorCode::ValidationFailed,
                             "run summary shots_hit must not exceed shots_fired");
    }
    return Status::ok_status();
}

Status io_error(std::string message) {
    return Status::error(ErrorCode::IoError, std::move(message));
}

} // namespace

Status StatsStore::initialize(const std::filesystem::path& storage_dir) {
    if (storage_dir.empty()) {
        return Status::error(ErrorCode::InvalidArgument, "stats storage directory is empty");
    }

    std::error_code ec;
    std::filesystem::create_directories(storage_dir, ec);
    if (ec) {
        return io_error("failed to create stats storage directory '" + storage_dir.string() +
                        "': " + ec.message());
    }
    if (!std::filesystem::is_directory(storage_dir, ec) || ec) {
        return io_error("stats storage path is not a directory: " + storage_dir.string());
    }

    const std::filesystem::path runs_path = storage_dir / kRunsFileName;
    std::vector<RunSummary> loaded;
    if (std::filesystem::exists(runs_path, ec)) {
        std::ifstream in(runs_path, std::ios::binary);
        if (!in) {
            return io_error("failed to open stats history file: " + runs_path.string());
        }
        std::string line;
        std::size_t line_number = 0;
        while (std::getline(in, line)) {
            ++line_number;
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.empty()) {
                continue;
            }
            try {
                loaded.push_back(run_from_json(nlohmann::json::parse(line)));
            } catch (const std::exception& error) {
                std::cerr << "stats: skipping malformed line " << line_number << " in "
                          << runs_path.string() << ": " << error.what() << '\n';
            }
        }
        if (in.bad()) {
            return io_error("failed while reading stats history file: " + runs_path.string());
        }
    } else if (ec) {
        return io_error("failed to inspect stats history file '" + runs_path.string() +
                        "': " + ec.message());
    }

    storage_dir_ = storage_dir;
    runs_ = std::move(loaded);
    initialized_ = true;
    ++revision_;
    return Status::ok_status();
}

Status StatsStore::record_run(const RunSummary& summary) {
    if (!initialized_) {
        return io_error("stats store is not initialized");
    }
    if (const Status valid = validate_run_summary(summary); !valid.ok()) {
        return valid;
    }

    std::string line;
    try {
        line = run_to_json(summary).dump();
    } catch (const std::exception& error) {
        return Status::error(ErrorCode::ParseError,
                             std::string("failed to serialize run summary: ") + error.what());
    }

    const std::filesystem::path runs_path = storage_dir_ / kRunsFileName;
    std::ofstream out(runs_path, std::ios::binary | std::ios::app);
    if (!out) {
        return io_error("failed to open stats history file for append: " + runs_path.string());
    }
    out << line << '\n';
    out.flush();
    if (!out) {
        return io_error("failed to append run to stats history file: " + runs_path.string());
    }
    out.close();
    if (!out) {
        return io_error("failed to close stats history file: " + runs_path.string());
    }

    runs_.push_back(summary);
    ++revision_;
    return Status::ok_status();
}

std::vector<RunSummary> StatsStore::query_runs(std::string_view scenario_id,
                                               std::size_t max_count) const {
    std::vector<RunSummary> result;
    if (max_count == 0) {
        return result;
    }

    std::vector<const RunSummary*> matching;
    for (const RunSummary& run : runs_) {
        if (run.scenario_id == scenario_id) {
            matching.push_back(&run);
        }
    }
    const std::size_t start = matching.size() > max_count ? matching.size() - max_count : 0;
    result.reserve(matching.size() - start);
    for (std::size_t i = start; i < matching.size(); ++i) {
        result.push_back(*matching[i]);
    }
    return result;
}

std::vector<RunSummary> StatsStore::query_recent_runs(std::size_t max_count) const {
    std::vector<RunSummary> result;
    const std::size_t count = std::min(max_count, runs_.size());
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        result.push_back(runs_[runs_.size() - 1 - i]);
    }
    return result;
}

ScenarioAggregateStats StatsStore::aggregate_for_scenario(std::string_view scenario_id) const {
    ScenarioAggregateStats aggregate;
    aggregate.scenario_id = std::string(scenario_id);

    double score_sum = 0.0;
    double accuracy_sum = 0.0;
    float best_ttk = std::numeric_limits<float>::max();
    bool have_ttk = false;

    for (const RunSummary& run : runs_) {
        if (run.scenario_id != scenario_id) {
            continue;
        }
        const double score = std::isfinite(run.final_score) ? run.final_score : 0.0;
        const float accuracy = std::isfinite(run.accuracy_percent) ? run.accuracy_percent : 0.0f;
        if (aggregate.total_runs == 0 || score > aggregate.best_score) {
            aggregate.best_score = score;
        }
        if (aggregate.total_runs == 0 || accuracy > aggregate.best_accuracy_percent) {
            aggregate.best_accuracy_percent = accuracy;
        }
        score_sum += score;
        accuracy_sum += static_cast<double>(accuracy);
        aggregate.total_runs += 1;
        aggregate.last_run = run;
        if (run.kills > 0 && std::isfinite(run.average_ttk_ms) && run.average_ttk_ms > 0.0f &&
            run.average_ttk_ms < best_ttk) {
            best_ttk = run.average_ttk_ms;
            have_ttk = true;
        }
    }

    if (aggregate.total_runs > 0) {
        const double total = static_cast<double>(aggregate.total_runs);
        aggregate.average_score = score_sum / total;
        aggregate.average_accuracy_percent = static_cast<float>(accuracy_sum / total);
        aggregate.best_ttk_ms = have_ttk ? best_ttk : 0.0f;
    }
    return aggregate;
}

Status StatsStore::export_csv(const std::filesystem::path& output_path) const {
    if (!initialized_) {
        return io_error("stats store is not initialized");
    }
    if (output_path.empty()) {
        return Status::error(ErrorCode::InvalidArgument, "CSV output path is empty");
    }
    if (output_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(output_path.parent_path(), ec);
        if (ec) {
            return io_error("failed to create CSV output directory '" +
                            output_path.parent_path().string() + "': " + ec.message());
        }
    }

    std::ofstream out(output_path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return io_error("failed to open CSV output file: " + output_path.string());
    }

    out << kCsvHeader << '\n';
    for (const RunSummary& run : runs_) {
        out << format_number(run.epoch_seconds) << ',' << csv_escape(run.scenario_id) << ','
            << csv_escape(run.scenario_name) << ',' << csv_escape(mode_name(run.mode)) << ','
            << format_number(run.final_score) << ',' << format_number(run.accuracy_percent) << ','
            << format_number(run.time_on_target_percent) << ',' << format_number(run.shots_fired)
            << ',' << format_number(run.shots_hit) << ',' << format_number(run.kills) << ','
            << format_number(run.average_ttk_ms) << ',' << format_number(run.duration_seconds)
            << ',' << format_number(run.cm_per_360) << ',' << format_number(run.fov_degrees) << ','
            << (run.completed_full_duration ? "true" : "false") << '\n';
    }
    out.flush();
    if (!out) {
        return io_error("failed to write CSV output file: " + output_path.string());
    }
    out.close();
    if (!out) {
        return io_error("failed to close CSV output file: " + output_path.string());
    }
    return Status::ok_status();
}

std::unique_ptr<IStatsStore> create_stats_store() {
    return std::make_unique<StatsStore>();
}

} // namespace aim
