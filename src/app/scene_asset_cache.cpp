#include "scene_asset_cache.hpp"

#include <cstddef>
#include <iostream>
#include <utility>

namespace aim::app {
namespace {

bool should_tint_material(const MaterialData& mat) noexcept {
    // Preserve authentic PBR textures on realistic soldier / tactical bot models instead of
    // washing them out with a flat solid scenario tint.
    if (mat.albedo_texture_index >= 0) {
        return false;
    }
    const std::string_view name(mat.name);
    if (name.find("Frame") != std::string_view::npos ||
        name.find("Joint") != std::string_view::npos ||
        name.find("Band") != std::string_view::npos ||
        name.find("Visor") != std::string_view::npos) {
        return false;
    }
    return true;
}

} // namespace

std::vector<UploadedModelPart> SceneAssetCache::upload_model_asset(IRenderer& renderer,
                                                                   const ModelAsset& model,
                                                                   bool target_tint_rules,
                                                                   float local_half_width) {
    std::vector<TextureHandle> tex_handles;
    tex_handles.reserve(model.textures.size());
    for (const TextureData& tex : model.textures) {
        auto uploaded = renderer.upload_texture(tex);
        if (!uploaded.ok()) {
            std::cerr << "[renderer] Texture upload failed (" << tex.name
                      << "): " << uploaded.error().message << "\n";
        }
        tex_handles.push_back(uploaded.ok() ? uploaded.value() : TextureHandle{});
    }

    const auto resolve_tex = [&](std::int32_t idx) noexcept -> TextureHandle {
        if (idx >= 0 && static_cast<std::size_t>(idx) < tex_handles.size()) {
            return tex_handles[static_cast<std::size_t>(idx)];
        }
        return TextureHandle{};
    };

    std::vector<MaterialHandle> mat_handles;
    std::vector<bool> mat_tint_flags;
    std::vector<bool> mat_has_albedo;
    mat_handles.reserve(model.materials.size());
    mat_tint_flags.reserve(model.materials.size());
    mat_has_albedo.reserve(model.materials.size());
    for (const MaterialData& mat : model.materials) {
        auto created = renderer.create_material(mat, resolve_tex(mat.albedo_texture_index),
                                                resolve_tex(mat.normal_texture_index),
                                                resolve_tex(mat.metallic_roughness_texture_index));
        if (!created.ok()) {
            std::cerr << "[renderer] Material creation failed (" << mat.name
                      << "): " << created.error().message << "\n";
        }
        mat_handles.push_back(created.ok() ? created.value() : MaterialHandle{});
        mat_tint_flags.push_back(target_tint_rules ? should_tint_material(mat) : true);
        mat_has_albedo.push_back(mat.albedo_texture_index >= 0);
    }

    std::vector<UploadedModelPart> parts;
    parts.reserve(model.meshes.size());
    for (const MeshData& mesh : model.meshes) {
        if (mesh.vertices.empty() || mesh.indices.empty()) {
            continue;
        }
        auto mesh_h = renderer.upload_mesh(mesh);
        if (!mesh_h.ok()) {
            std::cerr << "[renderer] Mesh upload failed (" << mesh.name
                      << "): " << mesh_h.error().message << "\n";
            continue;
        }
        MaterialHandle mat_h;
        bool tint = true;
        bool has_albedo = false;
        if (mesh.material_index < mat_handles.size()) {
            mat_h = mat_handles[mesh.material_index];
            tint = mat_tint_flags[mesh.material_index];
            has_albedo = mat_has_albedo[mesh.material_index];
        }
        parts.push_back({mesh_h.value(), mat_h, tint, has_albedo, local_half_width});
    }
    return parts;
}

void SceneAssetCache::ensure_arena_loaded(IAssetLoader& asset_loader, IRenderer& renderer,
                                          const std::filesystem::path& assets_dir,
                                          std::string_view arena_id) {
    const std::string key(arena_id);
    active_arena_id_ = key;
    if (arena_cache_.contains(key)) {
        return;
    }

    const ArenaSpecInfo& spec = arena_spec_or_default(arena_id);
    const std::filesystem::path glb_path = assets_dir / "models" / spec.glb_filename;
    std::vector<UploadedModelPart> parts;
    if (std::filesystem::exists(glb_path)) {
        auto loaded = asset_loader.load_glb(glb_path);
        if (loaded.ok()) {
            for (MaterialData& m : loaded.value().materials) {
                if (spec.uses_procedural_grid(m.name)) {
                    m.procedural_grid = true;
                }
            }
            parts = upload_model_asset(renderer, loaded.value(), false);
        } else {
            std::cerr << "[assets] Failed to load arena '" << glb_path.string()
                      << "': " << loaded.error().message << " (using procedural fallback)\n";
        }
    }
    if (parts.empty()) {
        const ModelAsset fallback_arena = asset_loader.generate_arena_room({12.0f, 6.0f, 14.0f});
        parts = upload_model_asset(renderer, fallback_arena, false);
    }
    arena_cache_[key] = std::move(parts);
}

Status SceneAssetCache::load_initial_assets(IAssetLoader& asset_loader, IRenderer& renderer,
                                            ISimulation& simulation,
                                            const std::filesystem::path& assets_dir,
                                            std::string_view initial_arena_id) {
    MaterialData target_mat_data;
    target_mat_data.name = "TargetDefault";
    target_mat_data.base_color_factor = {1.0f, 1.0f, 1.0f, 1.0f};
    target_mat_data.metallic_factor = 0.14f;
    target_mat_data.roughness_factor = 0.34f;
    auto mat_res = renderer.create_material(target_mat_data, TextureHandle{}, TextureHandle{},
                                            TextureHandle{});
    if (!mat_res.ok()) {
        return Status::error(mat_res.error().code, mat_res.error().message);
    }
    target_material_ = mat_res.value();

    // Load initial preferred arena.
    ensure_arena_loaded(asset_loader, renderer, assets_dir, initial_arena_id);

    // Target sphere visual model.
    const std::filesystem::path sphere_glb = assets_dir / "models" / "target_sphere.glb";
    if (std::filesystem::exists(sphere_glb)) {
        auto loaded = asset_loader.load_glb(sphere_glb);
        if (loaded.ok() && !loaded.value().meshes.empty()) {
            sphere_target_parts_ = upload_model_asset(renderer, loaded.value(), true);
        } else if (!loaded.ok()) {
            std::cerr << "[assets] Failed to load '" << sphere_glb.string()
                      << "': " << loaded.error().message << " (using procedural fallback)\n";
        }
    }
    if (sphere_target_parts_.empty()) {
        const MeshData proc_sphere = asset_loader.generate_sphere(1.0f, 24, 32);
        auto uploaded = renderer.upload_mesh(proc_sphere);
        if (!uploaded.ok()) {
            return Status::error(uploaded.error().code, uploaded.error().message);
        }
        sphere_target_parts_.push_back(
            {uploaded.value(), target_material_, true, false, kFallbackCapsuleLocalHalfWidth});
    }

    // Realistic tactical soldier humanoid bot visual model.
    const std::filesystem::path bot_glb = assets_dir / "models" / "target_bot.glb";
    if (std::filesystem::exists(bot_glb)) {
        auto loaded = asset_loader.load_glb(bot_glb);
        if (loaded.ok() && !loaded.value().meshes.empty()) {
            capsule_target_parts_ =
                upload_model_asset(renderer, loaded.value(), true, kHumanoidBotLocalHalfWidth);
            if (!capsule_target_parts_.empty()) {
                const MeshHandle key_handle = capsule_target_parts_.front().mesh;
                custom_target_models_["models/target_bot.glb"] = capsule_target_parts_;
                custom_models_by_handle_[key_handle.value] = capsule_target_parts_;
                simulation.register_collision_mesh("models/target_bot.glb", key_handle,
                                                   loaded.value().combined_collision);
            }
        } else if (!loaded.ok()) {
            std::cerr << "[assets] Failed to load '" << bot_glb.string()
                      << "': " << loaded.error().message << " (using procedural fallback)\n";
        }
    }
    if (capsule_target_parts_.empty()) {
        const MeshData proc_capsule = asset_loader.generate_capsule(0.5f, 0.5f, 12, 24);
        auto uploaded = renderer.upload_mesh(proc_capsule);
        if (!uploaded.ok()) {
            return Status::error(uploaded.error().code, uploaded.error().message);
        }
        capsule_target_parts_.push_back(
            {uploaded.value(), target_material_, true, false, kFallbackCapsuleLocalHalfWidth});
    }

    // Load weapon viewmodels (HK 416 rifle, TTI Pit Viper pistol, and minimal fallback).
    const auto load_vm = [&](const char* key, const char* filename) {
        const std::filesystem::path full = assets_dir / "models" / filename;
        if (std::filesystem::exists(full)) {
            auto loaded = asset_loader.load_glb(full);
            if (loaded.ok() && !loaded.value().meshes.empty()) {
                viewmodel_models_[key] = upload_model_asset(renderer, loaded.value(), false);
            } else if (!loaded.ok()) {
                std::cerr << "[assets] Failed to load viewmodel '" << full.string()
                          << "': " << loaded.error().message << "\n";
            }
        }
    };
    for (const WeaponSpecInfo& spec : kWeaponCatalog) {
        load_vm(spec.id, spec.glb_filename);
    }

    return Status::ok_status();
}

void SceneAssetCache::ensure_scenario_mesh_assets(IAssetLoader& asset_loader, IRenderer& renderer,
                                                  ISimulation& simulation,
                                                  const std::filesystem::path& assets_dir,
                                                  const ScenarioDefinition& scenario) {
    for (const TargetArchetype& arch : scenario.targets) {
        if (arch.mesh_asset.empty() || custom_target_models_.contains(arch.mesh_asset)) {
            continue;
        }
        const std::filesystem::path full = assets_dir / arch.mesh_asset;
        if (!std::filesystem::exists(full)) {
            continue;
        }
        auto loaded = asset_loader.load_glb(full);
        if (loaded.ok() && !loaded.value().meshes.empty()) {
            auto parts = upload_model_asset(renderer, loaded.value(), true);
            if (!parts.empty()) {
                const MeshHandle key_handle = parts.front().mesh;
                custom_target_models_[arch.mesh_asset] = parts;
                custom_models_by_handle_[key_handle.value] = std::move(parts);
                simulation.register_collision_mesh(arch.mesh_asset, key_handle,
                                                   loaded.value().combined_collision);
            }
        } else if (!loaded.ok()) {
            std::cerr << "[assets] Failed to load scenario mesh '" << full.string()
                      << "': " << loaded.error().message << "\n";
        }
    }
}

void SceneAssetCache::clear() {
    arena_cache_.clear();
    active_arena_id_ = kDefaultArenaId;
    viewmodel_models_.clear();
    sphere_target_parts_.clear();
    capsule_target_parts_.clear();
    target_material_ = MaterialHandle{};
    custom_target_models_.clear();
    custom_models_by_handle_.clear();
}

const std::vector<UploadedModelPart>* SceneAssetCache::active_arena_parts() const noexcept {
    if (const auto it = arena_cache_.find(active_arena_id_); it != arena_cache_.end()) {
        return &it->second;
    }
    return nullptr;
}

const std::vector<UploadedModelPart>*
SceneAssetCache::find_custom_model(MeshHandle handle) const noexcept {
    if (!handle.valid()) {
        return nullptr;
    }
    if (const auto it = custom_models_by_handle_.find(handle.value);
        it != custom_models_by_handle_.end()) {
        return &it->second;
    }
    return nullptr;
}

const std::vector<UploadedModelPart>*
SceneAssetCache::find_viewmodel(const std::string& requested_weapon_id,
                                std::string_view& out_resolved_weapon_id) const noexcept {
    if (const auto it = viewmodel_models_.find(requested_weapon_id);
        it != viewmodel_models_.end() && !it->second.empty()) {
        out_resolved_weapon_id = it->first;
        return &it->second;
    }
    if (const auto it_r = viewmodel_models_.find(kDefaultWeaponId);
        it_r != viewmodel_models_.end() && !it_r->second.empty()) {
        out_resolved_weapon_id = kDefaultWeaponId;
        return &it_r->second;
    }
    if (const auto it_m = viewmodel_models_.find("minimal");
        it_m != viewmodel_models_.end() && !it_m->second.empty()) {
        out_resolved_weapon_id = "minimal";
        return &it_m->second;
    }
    out_resolved_weapon_id = kDefaultWeaponId;
    return nullptr;
}

} // namespace aim::app
