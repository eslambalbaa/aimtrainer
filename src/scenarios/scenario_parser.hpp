#pragma once

#include "core/i_scenario.hpp"
#include "core/result.hpp"

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace aim::scenarios {

[[nodiscard]] Result<ScenarioDefinition> parse_scenario_content(const std::filesystem::path& path,
                                                                std::string_view bytes,
                                                                std::uint64_t hash);

[[nodiscard]] Result<PlaylistDefinition> parse_playlist_content(const std::filesystem::path& path,
                                                                std::string_view bytes,
                                                                std::uint64_t hash);

} // namespace aim::scenarios
