#pragma once

#include "core/app_config.hpp"
#include "core/result.hpp"

#include <filesystem>

namespace aim::app {

// Loads AppConfig from JSON; missing files return defaults with Status::ok_status().
// Malformed JSON populates out_config with defaults and returns ErrorCode::ParseError.
Status load_app_config(const std::filesystem::path& path, AppConfig& out_config);

Status save_app_config(const std::filesystem::path& path, const AppConfig& config);

} // namespace aim::app
