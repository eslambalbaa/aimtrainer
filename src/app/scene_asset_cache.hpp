#pragma once

#include "core/content_catalog.hpp"
#include "core/i_assets.hpp"
#include "core/i_renderer.hpp"
#include "core/i_scenario.hpp"
#include "core/i_simulation.hpp"
#include "core/result.hpp"
#include "core/target_geometry.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aim::app {

struct UploadedModelPart {
    MeshHandle mesh;
    MaterialHandle material;
    // True for untextured geometric target parts tinted by scenario color; false for
    // textured realistic models (e.g. tactical soldier) or dark frame joints.
    bool apply_target_tint = true;
    bool has_albedo_texture = false;
    float local_half_width = kFallbackCapsuleLocalHalfWidth;
};

class SceneAssetCache final : public NonCopyable {
public:
    Status load_initial_assets(IAssetLoader& asset_loader, IRenderer& renderer,
                               ISimulation& simulation, const std::filesystem::path& assets_dir,
                               std::string_view initial_arena_id);

    void ensure_arena_loaded(IAssetLoader& asset_loader, IRenderer& renderer,
                             const std::filesystem::path& assets_dir, std::string_view arena_id);

    void ensure_scenario_mesh_assets(IAssetLoader& asset_loader, IRenderer& renderer,
                                     ISimulation& simulation,
                                     const std::filesystem::path& assets_dir,
                                     const ScenarioDefinition& scenario);

    void clear();

    [[nodiscard]] const std::string& active_arena_id() const noexcept { return active_arena_id_; }
    [[nodiscard]] const std::vector<UploadedModelPart>* active_arena_parts() const noexcept;
    [[nodiscard]] const std::vector<UploadedModelPart>& sphere_target_parts() const noexcept {
        return sphere_target_parts_;
    }
    [[nodiscard]] const std::vector<UploadedModelPart>& capsule_target_parts() const noexcept {
        return capsule_target_parts_;
    }
    [[nodiscard]] MaterialHandle target_material() const noexcept { return target_material_; }
    [[nodiscard]] const std::vector<UploadedModelPart>*
    find_custom_model(MeshHandle handle) const noexcept;
    [[nodiscard]] const std::vector<UploadedModelPart>*
    find_viewmodel(const std::string& requested_weapon_id,
                   std::string_view& out_resolved_weapon_id) const noexcept;

private:
    std::vector<UploadedModelPart>
    upload_model_asset(IRenderer& renderer, const ModelAsset& model, bool target_tint_rules = false,
                       float local_half_width = kFallbackCapsuleLocalHalfWidth);

    std::unordered_map<std::string, std::vector<UploadedModelPart>> arena_cache_;
    std::string active_arena_id_ = kDefaultArenaId;
    std::unordered_map<std::string, std::vector<UploadedModelPart>> viewmodel_models_;
    std::vector<UploadedModelPart> sphere_target_parts_;
    std::vector<UploadedModelPart> capsule_target_parts_;
    MaterialHandle target_material_;
    std::unordered_map<std::string, std::vector<UploadedModelPart>> custom_target_models_;
    std::unordered_map<std::uint32_t, std::vector<UploadedModelPart>> custom_models_by_handle_;
};

} // namespace aim::app
