#pragma once

#include "core/i_assets.hpp"
#include "core/result.hpp"

#include <filesystem>

namespace aim::assets {

[[nodiscard]] Result<ModelAsset> load_gltf_model(const std::filesystem::path& path);

} // namespace aim::assets
