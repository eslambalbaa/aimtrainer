#pragma once

#include "core/i_simulation.hpp"
#include "core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aim {

struct ScenarioAggregateStats {
    std::string scenario_id;
    std::uint32_t total_runs = 0;
    double best_score = 0.0;
    double average_score = 0.0;
    float best_accuracy_percent = 0.0f;
    float average_accuracy_percent = 0.0f;
    float best_ttk_ms = 0.0f;
    std::optional<RunSummary> last_run;
};

class IStatsStore : public NonCopyable {
public:
    virtual ~IStatsStore() = default;

    // Storage directory must live inside the project workspace (e.g., user_data/stats).
    virtual Status initialize(const std::filesystem::path& storage_dir) = 0;
    virtual Status record_run(const RunSummary& summary) = 0;

    // Returns up to max_count matching runs in chronological (oldest-to-newest) order.
    [[nodiscard]] virtual std::vector<RunSummary> query_runs(std::string_view scenario_id,
                                                             std::size_t max_count = 100) const = 0;
    // Returns up to max_count most recent runs across all scenarios in newest-to-oldest order.
    [[nodiscard]] virtual std::vector<RunSummary>
    query_recent_runs(std::size_t max_count = 50) const = 0;
    [[nodiscard]] virtual ScenarioAggregateStats
    aggregate_for_scenario(std::string_view scenario_id) const = 0;

    // Monotonically incremented on initialize() and record_run() for UI cache invalidation.
    [[nodiscard]] virtual std::uint64_t revision() const { return 0; }

    virtual Status export_csv(const std::filesystem::path& output_path) const = 0;
};

std::unique_ptr<IStatsStore> create_stats_store();

} // namespace aim
