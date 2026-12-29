#pragma once

#include "core/i_stats.hpp"

#include <filesystem>
#include <vector>

namespace aim {

class StatsStore final : public IStatsStore {
public:
    StatsStore() = default;
    ~StatsStore() override = default;

    Status initialize(const std::filesystem::path& storage_dir) override;
    Status record_run(const RunSummary& summary) override;

    [[nodiscard]] std::vector<RunSummary> query_runs(std::string_view scenario_id,
                                                     std::size_t max_count = 100) const override;
    [[nodiscard]] std::vector<RunSummary>
    query_recent_runs(std::size_t max_count = 50) const override;
    [[nodiscard]] ScenarioAggregateStats
    aggregate_for_scenario(std::string_view scenario_id) const override;
    [[nodiscard]] std::uint64_t revision() const override { return revision_; }

    Status export_csv(const std::filesystem::path& output_path) const override;

private:
    std::filesystem::path storage_dir_;
    // Insertion order is chronological: runs are appended to runs.jsonl and loaded in file order.
    std::vector<RunSummary> runs_;
    std::uint64_t revision_ = 0;
    bool initialized_ = false;
};

} // namespace aim
