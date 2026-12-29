#include "application.hpp"

#include "config_io.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string_view>
#include <utility>

namespace aim::app {
namespace {

inline constexpr float kHotReloadIntervalSeconds = 0.25f;
inline constexpr float kHitmarkerFadeSeconds = 0.14f;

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

bool is_valid_arena_id(std::string_view arena_id) noexcept {
    return arena_id == "auto" || arena_id == "shooting_range" || arena_id == "desert_courtyard" ||
           arena_id == "sky_colosseum" || arena_id == "warehouse" || arena_id == "cyber_lab" ||
           arena_id == "minimal";
}

bool is_valid_weapon_id(std::string_view weapon_id) noexcept {
    return weapon_id == "rifle" || weapon_id == "pistol" || weapon_id == "minimal";
}

std::filesystem::path resolve_config_dir(const std::filesystem::path& root,
                                         const std::string& configured,
                                         const std::filesystem::path& fallback) {
    if (configured.empty()) {
        return fallback;
    }
    std::filesystem::path p(configured);
    if (p.is_relative()) {
        p = root / p;
    }
    std::error_code ec;
    if (std::filesystem::exists(p, ec)) {
        return p;
    }
    return fallback;
}

std::string_view arena_asset_filename(std::string_view arena_id) noexcept {
    if (arena_id == "desert_courtyard") {
        return "arena_desert_courtyard.glb";
    }
    if (arena_id == "sky_colosseum") {
        return "arena_sky_colosseum.glb";
    }
    if (arena_id == "warehouse") {
        return "arena_warehouse.glb";
    }
    if (arena_id == "cyber_lab") {
        return "arena_cyber_lab.glb";
    }
    if (arena_id == "minimal") {
        return "arena_minimal.glb";
    }
    return "arena_shooting_range.glb";
}

std::string arena_id_from_asset_path(std::string_view asset_path) {
    if (asset_path.find("desert_courtyard") != std::string_view::npos) {
        return "desert_courtyard";
    }
    if (asset_path.find("sky_colosseum") != std::string_view::npos) {
        return "sky_colosseum";
    }
    if (asset_path.find("warehouse") != std::string_view::npos) {
        return "warehouse";
    }
    if (asset_path.find("cyber_lab") != std::string_view::npos) {
        return "cyber_lab";
    }
    if (asset_path.find("arena_minimal") != std::string_view::npos) {
        return "minimal";
    }
    if (asset_path.find("shooting_range") != std::string_view::npos) {
        return "shooting_range";
    }
    return "shooting_range";
}

} // namespace

Application::~Application() {
    shutdown();
}

Status Application::initialize(const RuntimePaths& paths, const LaunchOptions& options) {
    if (initialized_) {
        return Status::ok_status();
    }

    paths_ = paths;
    options_ = options;

    if (Status cfg_st = load_app_config(paths_.config_path, config_); !cfg_st.ok()) {
        std::cerr << "[config] " << cfg_st.message() << " (using defaults)\n";
        push_toast("Config parse warning: using defaults");
    }

    paths_.scenarios_dir =
        resolve_config_dir(paths_.workspace_root, config_.scenarios_dir, paths_.scenarios_dir);
    paths_.playlists_dir =
        resolve_config_dir(paths_.workspace_root, config_.playlists_dir, paths_.playlists_dir);
    paths_.assets_dir =
        resolve_config_dir(paths_.workspace_root, config_.assets_dir, paths_.assets_dir);
    if (!config_.stats_dir.empty()) {
        std::filesystem::path stats_p(config_.stats_dir);
        paths_.stats_dir = stats_p.is_relative() ? (paths_.workspace_root / stats_p) : stats_p;
    }

    if (!options_.initial_arena.empty()) {
        if (is_valid_arena_id(options_.initial_arena)) {
            cli_original_arena_ = config_.video.selected_arena;
            config_.video.selected_arena = options_.initial_arena;
        } else {
            push_toast("Invalid --arena '" + options_.initial_arena + "', using config default");
        }
    }
    if (!options_.initial_weapon.empty()) {
        if (options_.initial_weapon == "none" || options_.initial_weapon == "off") {
            cli_original_vm_enabled_ = config_.video.viewmodel_enabled;
            config_.video.viewmodel_enabled = false;
        } else if (is_valid_weapon_id(options_.initial_weapon)) {
            cli_original_vm_enabled_ = config_.video.viewmodel_enabled;
            cli_original_weapon_ = config_.video.viewmodel_weapon;
            config_.video.viewmodel_enabled = true;
            config_.video.viewmodel_weapon = options_.initial_weapon;
        } else {
            push_toast("Invalid --weapon '" + options_.initial_weapon + "', using config default");
        }
    }

    platform_ = create_platform();
    platform_->set_raw_mouse_input(config_.aim.raw_mouse_input);
    WindowDesc win_desc;
    win_desc.title = "aimtrainer";
    win_desc.width = config_.video.width;
    win_desc.height = config_.video.height;
    win_desc.resizable = true;
    win_desc.window_mode = config_.video.window_mode;
    win_desc.borderless_fullscreen =
        (config_.video.window_mode == WindowMode::BorderlessFullscreen);
    win_desc.start_hidden = true;
    win_desc.icon_path = (paths_.assets_dir / "icons" / "aimtrainer.bmp").string();
    if (Status st = platform_->initialize(win_desc); !st.ok()) {
        return st;
    }
    if (config_.video.window_mode != WindowMode::Windowed) {
        last_fullscreen_mode_ = config_.video.window_mode;
    }
    native_display_extent_ = platform_->native_display_extent();
    available_resolutions_ = platform_->available_resolutions();

    asset_loader_ = create_asset_loader();

    renderer_ = create_renderer();
    RendererConfig rcfg;
    rcfg.present_mode = config_.video.present_mode;
    rcfg.msaa_samples = config_.video.msaa_samples;
#ifdef NDEBUG
    rcfg.enable_validation_layers = false;
#else
    rcfg.enable_validation_layers = true;
#endif
    rcfg.frames_in_flight = 2;
    rcfg.shader_dir = paths_.shader_dir;
    if (Status st = renderer_->initialize(*platform_, rcfg); !st.ok()) {
        shutdown();
        return st;
    }
    last_swapchain_gen_ = renderer_->swapchain_generation();
    last_extent_ = platform_->framebuffer_extent();

    ui_ = create_ui();
    if (Status st = ui_->initialize(*platform_, *renderer_, paths_.assets_dir); !st.ok()) {
        shutdown();
        return st;
    }

    audio_ = create_audio_engine();
    if (Status st = audio_->initialize(config_.audio); !st.ok()) {
        std::cerr << "[audio] " << st.message() << "\n";
    } else {
        bind_audio_cues();
    }

    movement_registry_ = create_default_movement_registry();
    scenario_repo_ = create_scenario_repository();
    if (Status st = scenario_repo_->initialize(paths_.scenarios_dir, paths_.playlists_dir);
        !st.ok()) {
        std::cerr << "[scenarios] " << st.message() << "\n";
        push_toast("Scenario load warning: " + st.message());
    }
    scenarios_ = scenario_repo_->list_scenarios();
    playlists_ = scenario_repo_->list_playlists();

    simulation_ = create_simulation();
    if (Status st = simulation_->initialize(*movement_registry_); !st.ok()) {
        shutdown();
        return st;
    }
    if (last_extent_.valid()) {
        simulation_->set_viewport_aspect(last_extent_.aspect_ratio());
    }

    stats_store_ = create_stats_store();
    if (Status st = stats_store_->initialize(paths_.stats_dir); !st.ok()) {
        std::cerr << "[stats] " << st.message() << "\n";
        push_toast("Stats init warning: " + st.message());
    }

    if (Status st = load_initial_assets(); !st.ok()) {
        shutdown();
        return st;
    }

    if (!options_.initial_scenario_id.empty()) {
        select_and_start_scenario(options_.initial_scenario_id, true);
    } else if (!scenarios_.empty()) {
        select_and_start_scenario(scenarios_.front().id, false);
    }

    frame_pacer_ = std::make_unique<FramePacer>();
    initialized_ = true;
    running_ = true;
    return Status::ok_status();
}

std::vector<Application::UploadedModelPart>
Application::upload_model_asset(const ModelAsset& model, bool target_tint_rules) {
    std::vector<TextureHandle> tex_handles;
    tex_handles.reserve(model.textures.size());
    for (const TextureData& tex : model.textures) {
        auto uploaded = renderer_->upload_texture(tex);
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
        auto created = renderer_->create_material(
            mat, resolve_tex(mat.albedo_texture_index), resolve_tex(mat.normal_texture_index),
            resolve_tex(mat.metallic_roughness_texture_index));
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
        auto mesh_h = renderer_->upload_mesh(mesh);
        if (!mesh_h.ok()) {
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
        parts.push_back({mesh_h.value(), mat_h, tint, has_albedo});
    }
    return parts;
}

std::string Application::resolve_arena_id(const ScenarioDefinition* scenario) const {
    if (!config_.video.selected_arena.empty() && config_.video.selected_arena != "auto") {
        return config_.video.selected_arena;
    }
    if (scenario != nullptr && !scenario->arena.model_asset.empty()) {
        return arena_id_from_asset_path(scenario->arena.model_asset);
    }
    return "shooting_range";
}

void Application::ensure_arena_loaded(std::string_view arena_id) {
    const std::string key(arena_id);
    active_arena_id_ = key;
    if (arena_cache_.contains(key)) {
        return;
    }

    const std::filesystem::path glb_path =
        paths_.assets_dir / "models" / arena_asset_filename(arena_id);
    std::vector<UploadedModelPart> parts;
    if (std::filesystem::exists(glb_path)) {
        auto loaded = asset_loader_->load_glb(glb_path);
        if (loaded.ok()) {
            for (MaterialData& m : loaded.value().materials) {
                if ((key == "minimal" && (m.name == "ArenaWallMat" || m.name == "ArenaFloorMat")) ||
                    (key == "cyber_lab" && m.name == "ArenaFloorMat")) {
                    m.procedural_grid = true;
                }
            }
            parts = upload_model_asset(loaded.value(), false);
        }
    }
    if (parts.empty()) {
        const ModelAsset fallback_arena = asset_loader_->generate_arena_room({12.0f, 6.0f, 14.0f});
        parts = upload_model_asset(fallback_arena, false);
    }
    arena_cache_[key] = std::move(parts);
}

EnvironmentLighting Application::lighting_for_arena(std::string_view arena_id) const {
    EnvironmentLighting l;
    if (arena_id == "desert_courtyard") {
        // Warm golden sunlit Mediterranean courtyard with open blue daylight sky.
        l.sun.direction = {-0.38f, -0.78f, -0.49f};
        l.sun.intensity = 3.60f;
        l.sun.color = {1.0f, 0.94f, 0.80f};
        l.sky_ambient = {0.36f, 0.46f, 0.62f};
        l.ground_ambient = {0.26f, 0.21f, 0.15f};
        l.clear_color = {0.38f, 0.62f, 0.90f, 1.0f};
        l.exposure = 1.05f;
        l.fog_strength = 0.10f;
        l.point_lights = {
            PointLight{{-8.5f, 3.3f, -5.0f}, 16.0f, {1.0f, 0.78f, 0.42f}, 6.0f},
            PointLight{{8.5f, 3.3f, -5.0f}, 16.0f, {1.0f, 0.78f, 0.42f}, 6.0f},
        };
    } else if (arena_id == "sky_colosseum") {
        // Open-air sunlit marble colosseum floating high in a crisp azure sky.
        l.sun.direction = {-0.34f, -0.76f, -0.55f};
        l.sun.intensity = 3.85f;
        l.sun.color = {1.0f, 0.96f, 0.88f};
        l.sky_ambient = {0.42f, 0.56f, 0.76f};
        l.ground_ambient = {0.26f, 0.25f, 0.24f};
        l.clear_color = {0.32f, 0.60f, 0.93f, 1.0f};
        l.exposure = 1.02f;
        l.fog_strength = 0.08f;
        l.point_lights = {
            PointLight{{-7.8f, 2.5f, -15.1f}, 14.0f, {0.22f, 0.86f, 1.0f}, 8.0f},
            PointLight{{7.8f, 2.5f, -15.1f}, 14.0f, {0.22f, 0.86f, 1.0f}, 8.0f},
        };
    } else if (arena_id == "warehouse") {
        // Industrial high-bay warehouse with warm overhead sodium lamps.
        l.sun.direction = {-0.25f, -0.92f, -0.30f};
        l.sun.intensity = 1.85f;
        l.sun.color = {0.96f, 0.92f, 0.86f};
        l.sky_ambient = {0.18f, 0.21f, 0.25f};
        l.ground_ambient = {0.10f, 0.10f, 0.11f};
        l.clear_color = {0.06f, 0.07f, 0.08f, 1.0f};
        l.exposure = 1.12f;
        l.fog_strength = 0.22f;
        l.point_lights = {
            PointLight{{0.0f, 8.6f, -5.5f}, 28.0f, {1.0f, 0.88f, 0.72f}, 28.0f},
            PointLight{{-5.5f, 8.6f, 0.0f}, 24.0f, {1.0f, 0.86f, 0.68f}, 18.0f},
            PointLight{{5.5f, 8.6f, 0.0f}, 24.0f, {1.0f, 0.86f, 0.68f}, 18.0f},
            PointLight{{0.0f, 8.6f, 5.5f}, 24.0f, {0.95f, 0.90f, 0.82f}, 16.0f},
        };
    } else if (arena_id == "cyber_lab") {
        // Sleek dark high-contrast esports training arena.
        l.sun.direction = {-0.30f, -0.88f, -0.36f};
        l.sun.intensity = 2.50f;
        l.sun.color = {0.92f, 0.97f, 1.0f};
        l.sky_ambient = {0.16f, 0.22f, 0.30f};
        l.ground_ambient = {0.07f, 0.09f, 0.13f};
        l.clear_color = {0.04f, 0.05f, 0.08f, 1.0f};
        l.exposure = 1.10f;
        l.fog_strength = 0.26f;
        l.point_lights = {
            PointLight{{0.0f, 9.2f, -5.0f}, 28.0f, {0.55f, 0.92f, 1.0f}, 24.0f},
            PointLight{{0.0f, 9.2f, 4.0f}, 26.0f, {1.0f, 0.62f, 0.44f}, 16.0f},
        };
    } else if (arena_id == "minimal") {
        // Classic distraction-free pro grid studio.
        l.sun.direction = {-0.32f, -0.86f, -0.39f};
        l.sun.intensity = 2.75f;
        l.sun.color = {1.0f, 0.98f, 0.94f};
        l.sky_ambient = {0.22f, 0.26f, 0.34f};
        l.ground_ambient = {0.09f, 0.11f, 0.14f};
        l.clear_color = {0.05f, 0.06f, 0.09f, 1.0f};
        l.exposure = 1.08f;
        l.fog_strength = 0.28f;
        l.point_lights = {
            PointLight{{0.0f, 9.5f, -5.0f}, 30.0f, {0.90f, 0.96f, 1.0f}, 22.0f},
            PointLight{{0.0f, 9.5f, 5.0f}, 30.0f, {0.95f, 0.96f, 1.0f}, 16.0f},
        };
    } else {
        // Tactical indoor shooting range: crisp neutral LED bay lights.
        l.sun.direction = {-0.28f, -0.90f, -0.34f};
        l.sun.intensity = 2.60f;
        l.sun.color = {0.98f, 0.98f, 0.96f};
        l.sky_ambient = {0.24f, 0.26f, 0.30f};
        l.ground_ambient = {0.13f, 0.13f, 0.14f};
        l.clear_color = {0.08f, 0.09f, 0.11f, 1.0f};
        l.exposure = 1.12f;
        l.fog_strength = 0.16f;
        l.point_lights = {
            PointLight{{0.0f, 9.0f, -6.0f}, 28.0f, {0.96f, 0.98f, 1.0f}, 26.0f},
            PointLight{{0.0f, 9.0f, 0.0f}, 28.0f, {0.96f, 0.98f, 1.0f}, 22.0f},
            PointLight{{0.0f, 9.0f, 6.0f}, 26.0f, {0.98f, 0.96f, 0.92f}, 18.0f},
        };
    }
    return l;
}

Status Application::load_initial_assets() {
    MaterialData target_mat_data;
    target_mat_data.name = "TargetDefault";
    target_mat_data.base_color_factor = {1.0f, 1.0f, 1.0f, 1.0f};
    target_mat_data.metallic_factor = 0.14f;
    target_mat_data.roughness_factor = 0.34f;
    auto mat_res = renderer_->create_material(target_mat_data, TextureHandle{}, TextureHandle{},
                                              TextureHandle{});
    if (!mat_res.ok()) {
        return Status::error(mat_res.error().code, mat_res.error().message);
    }
    target_material_ = mat_res.value();

    // Load initial preferred arena.
    ensure_arena_loaded(resolve_arena_id(nullptr));

    // Target sphere visual model.
    const std::filesystem::path sphere_glb = paths_.assets_dir / "models" / "target_sphere.glb";
    if (std::filesystem::exists(sphere_glb)) {
        auto loaded = asset_loader_->load_glb(sphere_glb);
        if (loaded.ok() && !loaded.value().meshes.empty()) {
            sphere_target_parts_ = upload_model_asset(loaded.value(), true);
        }
    }
    if (sphere_target_parts_.empty()) {
        const MeshData proc_sphere = asset_loader_->generate_sphere(1.0f, 24, 32);
        auto uploaded = renderer_->upload_mesh(proc_sphere);
        if (!uploaded.ok()) {
            return Status::error(uploaded.error().code, uploaded.error().message);
        }
        sphere_target_parts_.push_back({uploaded.value(), target_material_, true, false});
    }

    // Realistic tactical soldier humanoid bot visual model.
    const std::filesystem::path bot_glb = paths_.assets_dir / "models" / "target_bot.glb";
    if (std::filesystem::exists(bot_glb)) {
        auto loaded = asset_loader_->load_glb(bot_glb);
        if (loaded.ok() && !loaded.value().meshes.empty()) {
            capsule_target_parts_ = upload_model_asset(loaded.value(), true);
            if (!capsule_target_parts_.empty()) {
                const MeshHandle key_handle = capsule_target_parts_.front().mesh;
                custom_target_models_["models/target_bot.glb"] = capsule_target_parts_;
                custom_models_by_handle_[key_handle.value] = capsule_target_parts_;
                simulation_->register_collision_mesh("models/target_bot.glb", key_handle,
                                                     loaded.value().combined_collision);
            }
        }
    }
    if (capsule_target_parts_.empty()) {
        const MeshData proc_capsule = asset_loader_->generate_capsule(0.5f, 0.5f, 12, 24);
        auto uploaded = renderer_->upload_mesh(proc_capsule);
        if (!uploaded.ok()) {
            return Status::error(uploaded.error().code, uploaded.error().message);
        }
        capsule_target_parts_.push_back({uploaded.value(), target_material_, true, false});
    }

    // Load weapon viewmodels (HK 416 rifle, TTI Pit Viper pistol, and minimal fallback).
    const auto load_vm = [&](const char* key, const char* filename) {
        const std::filesystem::path full = paths_.assets_dir / "models" / filename;
        if (std::filesystem::exists(full)) {
            auto loaded = asset_loader_->load_glb(full);
            if (loaded.ok() && !loaded.value().meshes.empty()) {
                viewmodel_models_[key] = upload_model_asset(loaded.value(), false);
            }
        }
    };
    load_vm("rifle", "viewmodel_rifle.glb");
    load_vm("pistol", "viewmodel_pistol.glb");
    load_vm("minimal", "viewmodel_minimal.glb");

    return Status::ok_status();
}

void Application::bind_audio_cues() {
    if (!audio_) {
        return;
    }
    const auto try_bind = [&](AudioCue cue, const std::string& rel_path) {
        if (rel_path.empty()) {
            return;
        }
        const std::filesystem::path full = paths_.assets_dir / rel_path;
        if (!std::filesystem::exists(full)) {
            return;
        }
        auto snd = audio_->load_sound(full);
        if (snd.ok()) {
            (void)audio_->bind_cue(cue, snd.value());
        }
    };

    try_bind(AudioCue::Hit, config_.audio.hit_sound_asset);
    try_bind(AudioCue::Kill, config_.audio.kill_sound_asset);
    try_bind(AudioCue::Miss, config_.audio.miss_sound_asset);
    try_bind(AudioCue::CountdownTick, config_.audio.countdown_sound_asset);
    try_bind(AudioCue::UiClick, config_.audio.ui_click_sound_asset);
}

void Application::ensure_scenario_mesh_assets(const ScenarioDefinition& scenario) {
    for (const TargetArchetype& arch : scenario.targets) {
        if (arch.mesh_asset.empty() || custom_target_models_.contains(arch.mesh_asset)) {
            continue;
        }
        const std::filesystem::path full = paths_.assets_dir / arch.mesh_asset;
        if (!std::filesystem::exists(full)) {
            continue;
        }
        auto loaded = asset_loader_->load_glb(full);
        if (loaded.ok() && !loaded.value().meshes.empty()) {
            auto parts = upload_model_asset(loaded.value(), true);
            if (!parts.empty()) {
                const MeshHandle key_handle = parts.front().mesh;
                custom_target_models_[arch.mesh_asset] = parts;
                custom_models_by_handle_[key_handle.value] = std::move(parts);
                simulation_->register_collision_mesh(arch.mesh_asset, key_handle,
                                                     loaded.value().combined_collision);
            }
        }
    }
}

void Application::pause_run() {
    simulation_->set_paused(true);
    screen_ = UiScreen::PauseOverlay;
    resume_grace_frames_ = 0;
}

void Application::resume_from_pause() {
    simulation_->set_paused(false);
    screen_ = UiScreen::InGameHud;
    if (platform_) {
        platform_->focus_window();
    }
    // Brief grace period prevents Windows/SDL relative-mouse focus transitions from
    // spuriously re-triggering auto-pause, and prevents clicking "Resume" from firing a shot.
    resume_grace_frames_ = 6;
    suppress_next_fire_ = true;
}

bool Application::select_and_start_scenario(std::string_view scenario_id, bool start_immediately) {
    auto found = scenario_repo_->find_scenario(scenario_id);
    if (!found.ok()) {
        push_toast("Error: Scenario not found: " + std::string(scenario_id));
        return false;
    }
    ensure_scenario_mesh_assets(found.value());
    ensure_arena_loaded(resolve_arena_id(&found.value()));
    if (Status st = simulation_->load_scenario(found.value(), config_.aim, 0); !st.ok()) {
        push_toast("Error: Failed to load scenario: " + st.message());
        return false;
    }
    if (start_immediately) {
        simulation_->start_run();
        screen_ = UiScreen::InGameHud;
        if (platform_) {
            platform_->focus_window();
        }
        resume_grace_frames_ = 6;
        suppress_next_fire_ = true;
    }
    return true;
}

void Application::start_playlist(std::string_view playlist_id) {
    auto found = scenario_repo_->find_playlist(playlist_id);
    if (!found.ok() || found.value().entries.empty()) {
        push_toast("Error: Playlist unavailable: " + std::string(playlist_id));
        return;
    }
    active_playlist_ = found.value();
    playlist_state_ = PlaylistRunState{};
    playlist_state_.active = true;
    playlist_state_.playlist_id = active_playlist_->id;
    playlist_state_.playlist_name = active_playlist_->name;
    playlist_state_.entry_index = 0;
    playlist_state_.total_entries = active_playlist_->entries.size();
    playlist_state_.current_repeat = 0;
    playlist_state_.total_repeats = std::max(1u, active_playlist_->entries[0].play_count);

    if (!select_and_start_scenario(active_playlist_->entries[0].scenario_id, true)) {
        playlist_state_.active = false;
        active_playlist_.reset();
        screen_ = UiScreen::ScenarioBrowser;
    }
}

void Application::advance_playlist() {
    if (!active_playlist_.has_value() || !playlist_state_.active) {
        screen_ = UiScreen::ScenarioBrowser;
        return;
    }

    ++playlist_state_.current_repeat;
    if (playlist_state_.current_repeat >= playlist_state_.total_repeats) {
        playlist_state_.current_repeat = 0;
        ++playlist_state_.entry_index;
        if (playlist_state_.entry_index >= active_playlist_->entries.size()) {
            playlist_state_.active = false;
            active_playlist_.reset();
            push_toast("Playlist completed!");
            screen_ = UiScreen::ScenarioBrowser;
            return;
        }
        playlist_state_.total_repeats =
            std::max(1u, active_playlist_->entries[playlist_state_.entry_index].play_count);
    }

    const std::string& next_id = active_playlist_->entries[playlist_state_.entry_index].scenario_id;
    if (!select_and_start_scenario(next_id, true)) {
        playlist_state_.active = false;
        active_playlist_.reset();
        screen_ = UiScreen::ScenarioBrowser;
    }
}

void Application::apply_updated_config(const AppConfig& next_cfg, bool save_immediately) {
    AppConfig normalized = next_cfg;
    normalized.video.borderless_fullscreen =
        (normalized.video.window_mode == WindowMode::BorderlessFullscreen);

    const bool present_changed = normalized.video.present_mode != config_.video.present_mode;
    const bool display_changed = normalized.video.window_mode != config_.video.window_mode ||
                                 normalized.video.width != config_.video.width ||
                                 normalized.video.height != config_.video.height;
    const bool arena_changed = normalized.video.selected_arena != config_.video.selected_arena;
    const bool raw_mouse_changed = normalized.aim.raw_mouse_input != config_.aim.raw_mouse_input;
    const bool audio_assets_changed =
        normalized.audio.hit_sound_asset != config_.audio.hit_sound_asset ||
        normalized.audio.kill_sound_asset != config_.audio.kill_sound_asset ||
        normalized.audio.miss_sound_asset != config_.audio.miss_sound_asset ||
        normalized.audio.countdown_sound_asset != config_.audio.countdown_sound_asset ||
        normalized.audio.ui_click_sound_asset != config_.audio.ui_click_sound_asset;

    // If the user explicitly changed arena/weapon in UI, clear any temporary CLI override lock.
    if (arena_changed) {
        cli_original_arena_.reset();
    }
    if (normalized.video.viewmodel_weapon != config_.video.viewmodel_weapon) {
        cli_original_weapon_.reset();
    }
    if (normalized.video.viewmodel_enabled != config_.video.viewmodel_enabled) {
        cli_original_vm_enabled_.reset();
    }
    if (normalized.video.window_mode != WindowMode::Windowed) {
        last_fullscreen_mode_ = normalized.video.window_mode;
    }

    config_ = std::move(normalized);
    simulation_->update_aim_config(config_.aim);
    if (raw_mouse_changed && platform_) {
        platform_->set_raw_mouse_input(config_.aim.raw_mouse_input);
    }
    if (audio_) {
        audio_->apply_config(config_.audio);
        if (audio_assets_changed) {
            bind_audio_cues();
        }
    }
    if (present_changed) {
        (void)renderer_->set_present_mode(config_.video.present_mode);
    }
    if (display_changed && platform_) {
        if (Status dst = platform_->apply_display_settings(
                config_.video.window_mode, config_.video.width, config_.video.height);
            !dst.ok()) {
            push_toast("Error: Display change failed: " + dst.message());
        } else {
            native_display_extent_ = platform_->native_display_extent();
            available_resolutions_ = platform_->available_resolutions();
            const Extent2D fb = platform_->framebuffer_extent();
            if (fb.valid() && fb != last_extent_) {
                last_extent_ = fb;
                (void)renderer_->on_resize(fb);
                simulation_->set_viewport_aspect(fb.aspect_ratio());
            }
            if (screen_ == UiScreen::InGameHud) {
                platform_->focus_window();
                resume_grace_frames_ = std::max(resume_grace_frames_, 12u);
            }
        }
    }
    if (arena_changed) {
        ensure_arena_loaded(resolve_arena_id(simulation_->active_scenario()));
    }
    config_dirty_ = true;
    if (save_immediately) {
        flush_config_to_disk();
    } else {
        config_save_delay_s_ = 0.45f;
    }
}

void Application::flush_config_to_disk() {
    if (!config_dirty_) {
        return;
    }
    AppConfig to_save = config_;
    if (cli_original_arena_.has_value()) {
        to_save.video.selected_arena = *cli_original_arena_;
    }
    if (cli_original_weapon_.has_value()) {
        to_save.video.viewmodel_weapon = *cli_original_weapon_;
    }
    if (cli_original_vm_enabled_.has_value()) {
        to_save.video.viewmodel_enabled = *cli_original_vm_enabled_;
    }
    (void)save_app_config(paths_.config_path, to_save);
    config_dirty_ = false;
    config_save_delay_s_ = 0.0f;
}

void Application::handle_ui_actions(const std::vector<UiAction>& actions) {
    for (const UiAction& act : actions) {
        if (act.type != UiAction::Type::None && act.type != UiAction::Type::UpdateConfig &&
            audio_) {
            audio_->play_cue(AudioCue::UiClick);
        }

        switch (act.type) {
        case UiAction::Type::None:
            break;
        case UiAction::Type::NavigateScreen:
            screen_ = act.target_screen;
            break;
        case UiAction::Type::SelectScenario:
            playlist_state_.active = false;
            active_playlist_.reset();
            select_and_start_scenario(act.target_id, true);
            break;
        case UiAction::Type::StartPlaylist:
            start_playlist(act.target_id);
            break;
        case UiAction::Type::AdvancePlaylist:
            advance_playlist();
            break;
        case UiAction::Type::RestartRun:
            simulation_->restart_run();
            screen_ = UiScreen::InGameHud;
            if (platform_) {
                platform_->focus_window();
            }
            resume_grace_frames_ = 6;
            suppress_next_fire_ = true;
            break;
        case UiAction::Type::ResumeRun:
            resume_from_pause();
            break;
        case UiAction::Type::AbortToMenu:
            simulation_->abort_run();
            playlist_state_.active = false;
            active_playlist_.reset();
            screen_ = UiScreen::ScenarioBrowser;
            break;
        case UiAction::Type::ReloadScenarios:
            if (Status st = scenario_repo_->reload_all(); st.ok()) {
                scenarios_ = scenario_repo_->list_scenarios();
                playlists_ = scenario_repo_->list_playlists();
                push_toast("Reloaded " + std::to_string(scenarios_.size()) + " scenario(s)");
            } else {
                push_toast("Reload error: " + st.message());
            }
            break;
        case UiAction::Type::UpdateConfig:
            if (act.updated_config.has_value()) {
                apply_updated_config(*act.updated_config, act.force_save_config);
                if (act.force_save_config) {
                    push_toast("Settings saved");
                }
            }
            break;
        case UiAction::Type::ExportStatsCsv: {
            const std::filesystem::path csv_path = paths_.user_data_dir / "stats_export.csv";
            if (Status st = stats_store_->export_csv(csv_path); st.ok()) {
                push_toast("Exported CSV to user_data/stats_export.csv");
            } else {
                push_toast("CSV export failed: " + st.message());
            }
            break;
        }
        case UiAction::Type::RequestQuit:
            running_ = false;
            break;
        }
    }
}

void Application::poll_hot_reload(float dt_seconds) {
    hot_reload_accum_s_ += dt_seconds;
    if (hot_reload_accum_s_ < kHotReloadIntervalSeconds) {
        return;
    }
    hot_reload_accum_s_ = 0.0f;

    const HotReloadEvent ev = scenario_repo_->poll_hot_reload();
    for (const std::string& err : ev.errors) {
        push_toast("JSON error: " + err);
    }
    if (!ev.has_changes()) {
        return;
    }

    scenarios_ = scenario_repo_->list_scenarios();
    playlists_ = scenario_repo_->list_playlists();

    for (const std::string& sid : ev.modified_scenario_ids) {
        push_toast("Hot-reloaded scenario: " + sid);
        const ScenarioDefinition* active = simulation_->active_scenario();
        const RunPhase phase = simulation_->metrics().phase;
        if (active != nullptr && active->id == sid &&
            (phase == RunPhase::Idle || phase == RunPhase::Paused)) {
            if (select_and_start_scenario(sid, false)) {
                if (phase == RunPhase::Paused) {
                    // Re-enter a resumable Paused state so Resume never stalls in Idle.
                    simulation_->start_run();
                    simulation_->set_paused(true);
                }
            } else if (phase == RunPhase::Paused) {
                screen_ = UiScreen::ScenarioBrowser;
            }
        }
    }
    for (const std::string& pid : ev.modified_playlist_ids) {
        push_toast("Hot-reloaded playlist: " + pid);
        if (active_playlist_.has_value() && active_playlist_->id == pid) {
            auto refreshed = scenario_repo_->find_playlist(pid);
            if (refreshed.ok() && !refreshed.value().entries.empty()) {
                active_playlist_ = refreshed.value();
                playlist_state_.playlist_name = active_playlist_->name;
                playlist_state_.total_entries = active_playlist_->entries.size();
                if (playlist_state_.entry_index >= active_playlist_->entries.size()) {
                    playlist_state_.entry_index = active_playlist_->entries.size() - 1u;
                    playlist_state_.current_repeat = 0;
                }
                playlist_state_.total_repeats =
                    std::max(1u, active_playlist_->entries[playlist_state_.entry_index].play_count);
            } else {
                active_playlist_.reset();
                playlist_state_.active = false;
            }
        }
    }
}

void Application::push_toast(std::string message) {
    if (toasts_.size() >= 4) {
        toasts_.erase(toasts_.begin());
    }
    toasts_.push_back({std::move(message), 4.0f});
}

SceneFrame Application::build_scene_frame() const {
    SceneFrame frame;
    frame.camera = simulation_->camera();
    frame.lighting = lighting_for_arena(active_arena_id_);
    frame.viewmodel_fov_deg = config_.video.viewmodel_fov_deg;

    // Brief warm muzzle-flash light when firing with the weapon viewmodel visible.
    if (config_.video.viewmodel_enabled && vm_muzzle_flash_ > 0.01f &&
        frame.lighting.point_lights.size() < 8u) {
        const CameraState& cam = frame.camera;
        const math::vec3 muzzle_pos =
            cam.position + cam.right() * 0.20f - cam.up() * 0.14f + cam.forward() * 0.85f;
        frame.lighting.point_lights.push_back(
            PointLight{muzzle_pos, 9.0f, {1.0f, 0.76f, 0.36f}, 18.0f * vm_muzzle_flash_});
    }

    if (const auto arena_it = arena_cache_.find(active_arena_id_); arena_it != arena_cache_.end()) {
        frame.opaque_instances.reserve(arena_it->second.size());
        for (const UploadedModelPart& part : arena_it->second) {
            RenderInstance inst;
            inst.mesh = part.mesh;
            inst.material = part.material;
            inst.model_matrix = math::mat4::identity();
            frame.opaque_instances.push_back(inst);
        }
    }

    const auto targets = simulation_->targets();
    for (const TargetSnapshot& t : targets) {
        const std::vector<UploadedModelPart>* model_parts = &sphere_target_parts_;
        math::vec3 visual_scale = t.transform.scale;

        if (t.mesh_override.valid()) {
            if (const auto it = custom_models_by_handle_.find(t.mesh_override.value);
                it != custom_models_by_handle_.end()) {
                model_parts = &it->second;
            }
        } else if (t.shape == HitShapeType::Capsule) {
            model_parts = &capsule_target_parts_;
        }

        const bool is_textured_humanoid =
            !model_parts->empty() && model_parts->front().has_albedo_texture;

        if (t.shape == HitShapeType::Capsule) {
            const float vertical = std::max(0.1f, t.half_height + t.radius);
            if (is_textured_humanoid) {
                // Match horizontal shoulder silhouette to capsule hitbox radius while keeping
                // vertical height exact (target_bot.glb local half-width is 0.492).
                const float radial = std::max(0.05f, t.radius) / 0.492f;
                visual_scale = {radial, vertical, radial};
            } else {
                const float radial = std::max(0.05f, t.radius) / 0.42f;
                visual_scale = {radial, vertical, radial};
            }
        } else if (t.shape == HitShapeType::Sphere) {
            visual_scale = {t.radius, t.radius, t.radius};
        }

        const float hp_frac =
            (t.max_hp > 1.0f && t.max_hp < 500.0f) ? math::saturate(t.hp / t.max_hp) : 1.0f;
        const math::mat4 model_mat =
            math::mat4::trs(t.transform.position, t.transform.rotation, visual_scale);

        for (const UploadedModelPart& part : *model_parts) {
            RenderInstance inst;
            inst.mesh = part.mesh;
            inst.material = part.material.valid() ? part.material : target_material_;
            inst.model_matrix = model_mat;
            inst.tint_color = part.apply_target_tint ? t.color : math::vec4{1.0f, 1.0f, 1.0f, 1.0f};
            inst.hit_flash = t.hit_flash;
            inst.health_fraction = hp_frac;
            inst.rim_strength = part.has_albedo_texture ? 0.28f : 0.68f;
            frame.target_instances.push_back(inst);
        }
    }

    if (config_.video.viewmodel_enabled &&
        (screen_ == UiScreen::InGameHud || screen_ == UiScreen::PauseOverlay)) {
        const std::vector<UploadedModelPart>* vm_parts = nullptr;
        if (const auto it = viewmodel_models_.find(config_.video.viewmodel_weapon);
            it != viewmodel_models_.end() && !it->second.empty()) {
            vm_parts = &it->second;
        } else if (const auto it_r = viewmodel_models_.find("rifle");
                   it_r != viewmodel_models_.end() && !it_r->second.empty()) {
            vm_parts = &it_r->second;
        } else if (const auto it_m = viewmodel_models_.find("minimal");
                   it_m != viewmodel_models_.end() && !it_m->second.empty()) {
            vm_parts = &it_m->second;
        }

        if (vm_parts != nullptr) {
            const CameraState& cam = frame.camera;
            const bool is_pistol = (config_.video.viewmodel_weapon == "pistol");
            const bool is_rifle = (config_.video.viewmodel_weapon == "rifle");

            const float idle_bob_x = std::sin(elapsed_s_ * 1.85f) * 0.0022f;
            const float idle_bob_y = std::cos(elapsed_s_ * 3.70f) * 0.0018f;

            const float right_off = is_pistol ? 0.18f : 0.22f;
            const float down_off = is_pistol ? 0.16f : (is_rifle ? 0.19f : 0.20f);
            const float fwd_off = is_pistol ? 0.36f : (is_rifle ? 0.48f : 0.42f);
            const float vm_scale = is_pistol ? 1.00f : (is_rifle ? 0.86f : 1.0f);

            const float recoil_back = vm_recoil_ * (is_pistol ? 0.032f : 0.042f);
            const float recoil_pitch = vm_recoil_ * (is_pistol ? 0.14f : 0.075f);
            const float reload_drop = vm_reload_tilt_ * 0.09f;

            const math::vec3 vm_pos =
                cam.position + cam.right() * (right_off + idle_bob_x - vm_sway_x_) -
                cam.up() * (down_off - idle_bob_y + vm_sway_y_ + reload_drop) +
                cam.forward() * (fwd_off - recoil_back);

            // Slight natural inward cant + recoil pitch + sway + reload roll.
            const math::quat local_rot = math::quat::from_euler_yxz(
                0.035f - vm_sway_x_ * 1.2f,
                recoil_pitch - vm_sway_y_ * 1.2f - vm_reload_tilt_ * 0.35f,
                -vm_reload_tilt_ * 0.42f - vm_sway_x_ * 1.8f);
            const math::quat vm_rot = cam.orientation() * local_rot;
            const math::mat4 vm_mat =
                math::mat4::trs(vm_pos, vm_rot, {vm_scale, vm_scale, vm_scale});

            for (const UploadedModelPart& part : *vm_parts) {
                RenderInstance inst;
                inst.mesh = part.mesh;
                inst.material = part.material;
                inst.model_matrix = vm_mat;
                frame.viewmodel_instances.push_back(inst);
            }
        }
    }

    return frame;
}

void Application::render_startup_frame() {
    if (!ui_ || !renderer_ || !platform_ || !simulation_) {
        return;
    }

    const auto draw_once = [&]() {
        if (platform_->is_minimized()) {
            return;
        }
        const FrameTiming timing{};
        const RendererStats rstats = renderer_->stats();
        const auto last_summary = simulation_->last_run_summary();
        std::vector<std::string> empty_toasts;
        std::vector<UiAction> discard_actions;

        UiFrameState ui_state;
        ui_state.screen = screen_;
        ui_state.timing = &timing;
        ui_state.renderer_stats = &rstats;
        ui_state.live_metrics = &simulation_->metrics();
        ui_state.active_scenario = simulation_->active_scenario();
        ui_state.post_run_summary = last_summary.has_value() ? &(*last_summary) : nullptr;
        ui_state.playlist_state = &playlist_state_;
        ui_state.scenarios = scenarios_;
        ui_state.playlists = playlists_;
        ui_state.config = &config_;
        ui_state.stats_store = stats_store_.get();
        ui_state.toast_messages = empty_toasts;
        ui_state.available_resolutions = available_resolutions_;
        ui_state.current_framebuffer_extent = last_extent_;
        ui_state.native_display_extent = native_display_extent_;
        ui_state.hitmarker_alpha = hitmarker_alpha_;
        ui_state.hitmarker_kill = hitmarker_kill_;

        ui_->begin_frame();
        ui_->build_frame(ui_state, discard_actions);
        ui_->end_frame();

        const SceneFrame scene = build_scene_frame();
        (void)renderer_->render_frame(scene);
        renderer_->wait_idle();
    };

    // Render frame 0 while hidden so the window reveals with a complete frame instead of flashing.
    draw_once();
    platform_->show_window();

    const Extent2D fb_extent = platform_->framebuffer_extent();
    const bool extent_changed = fb_extent.valid() && fb_extent != last_extent_;
    if (extent_changed) {
        last_extent_ = fb_extent;
        (void)renderer_->on_resize(fb_extent);
        simulation_->set_viewport_aspect(fb_extent.aspect_ratio());
    }

    const std::uint64_t sc_gen = renderer_->swapchain_generation();
    const bool sc_changed = (sc_gen != last_swapchain_gen_);
    if (sc_changed) {
        last_swapchain_gen_ = sc_gen;
        ui_->on_swapchain_recreated(renderer_->ui_vulkan_context());
    }

    if (extent_changed || sc_changed) {
        draw_once();
    }

    if (screen_ == UiScreen::InGameHud) {
        platform_->focus_window();
        resume_grace_frames_ = 6;
    }
}

int Application::run() {
    if (!initialized_) {
        return 1;
    }

    render_startup_frame();

    const auto loop_start_tp = std::chrono::steady_clock::now();
    const std::uint64_t start_ns = platform_->now_ns();
    std::uint64_t prev_ns = start_ns;
    std::uint64_t frame_index = 0;

    InputSnapshot input;
    std::vector<SimEvent> sim_events;
    std::vector<UiAction> ui_actions;
    std::vector<std::string> toast_strings;

    while (running_) {
        const auto frame_start_tp = std::chrono::steady_clock::now();
        const std::uint64_t now_ns = platform_->now_ns();
        const std::uint64_t delta_ns = now_ns >= prev_ns ? (now_ns - prev_ns) : 0ull;
        const double raw_dt_s = static_cast<double>(delta_ns) * 1.0e-9;
        const double dt_s = std::clamp(raw_dt_s, 0.0, 0.1);
        prev_ns = now_ns;
        elapsed_s_ += static_cast<float>(dt_s);

        FrameTiming timing;
        timing.dt_seconds = dt_s;
        timing.elapsed_seconds =
            now_ns >= start_ns ? static_cast<double>(now_ns - start_ns) * 1.0e-9 : 0.0;
        timing.frame_index = frame_index;
        timing.timestamp_ns = now_ns;
        timing.frame_time_ms = static_cast<float>(raw_dt_s * 1000.0);
        timing.fps_instant = raw_dt_s > 1.0e-6 ? static_cast<float>(1.0 / raw_dt_s) : 0.0f;

        if (!platform_->poll_events(input)) {
            running_ = false;
            break;
        }

        const Extent2D fb_extent = platform_->framebuffer_extent();
        if (fb_extent.valid() && fb_extent != last_extent_) {
            last_extent_ = fb_extent;
            (void)renderer_->on_resize(fb_extent);
            simulation_->set_viewport_aspect(fb_extent.aspect_ratio());
        }

        const Extent2D cur_native = platform_->native_display_extent();
        if (cur_native.valid() && cur_native != native_display_extent_) {
            native_display_extent_ = cur_native;
            available_resolutions_ = platform_->available_resolutions();
        }

        const std::uint64_t sc_gen = renderer_->swapchain_generation();
        if (sc_gen != last_swapchain_gen_) {
            last_swapchain_gen_ = sc_gen;
            ui_->on_swapchain_recreated(renderer_->ui_vulkan_context());
        }

        poll_hot_reload(static_cast<float>(dt_s));

        if (config_dirty_) {
            config_save_delay_s_ -= static_cast<float>(dt_s);
            if (config_save_delay_s_ <= 0.0f) {
                flush_config_to_disk();
            }
        }

        // Only suppress character hotkeys (V, R) while actively typing in a UI text field;
        // ImGui's NavEnableKeyboard sets WantCaptureKeyboard on every menu window, which must
        // never block F11 or PauseOverlay shortcuts.
        const bool ui_wants_text =
            (screen_ != UiScreen::InGameHud) && ui_ && ui_->wants_text_input();

        const bool alt_enter =
            (input.is_key_down(Key::LeftAlt) || input.is_key_down(Key::RightAlt)) &&
            input.was_key_pressed(Key::Return);
        if (input.was_key_pressed(Key::F11) || alt_enter) {
            AppConfig toggled = config_;
            if (toggled.video.window_mode == WindowMode::Windowed) {
                toggled.video.window_mode = last_fullscreen_mode_;
            } else {
                last_fullscreen_mode_ = toggled.video.window_mode;
                toggled.video.window_mode = WindowMode::Windowed;
            }
            toggled.video.borderless_fullscreen =
                (toggled.video.window_mode == WindowMode::BorderlessFullscreen);
            apply_updated_config(toggled, true);
            const char* mode_label = "Windowed";
            if (config_.video.window_mode == WindowMode::BorderlessFullscreen) {
                mode_label = "Windowed Fullscreen";
            } else if (config_.video.window_mode == WindowMode::ExclusiveFullscreen) {
                mode_label = "Fullscreen";
            }
            push_toast(std::string("Display Mode: ") + mode_label);
        }

        // Quick hotkey (V) to show/hide weapon viewmodel anytime during gameplay or pause.
        if (!ui_wants_text && input.was_key_pressed(Key::V) &&
            (screen_ == UiScreen::InGameHud || screen_ == UiScreen::PauseOverlay)) {
            AppConfig toggled = config_;
            toggled.video.viewmodel_enabled = !toggled.video.viewmodel_enabled;
            apply_updated_config(toggled, true);
            push_toast(toggled.video.viewmodel_enabled ? "Weapon Viewmodel: ON"
                                                       : "Weapon Viewmodel: OFF");
        }

        if (resume_grace_frames_ > 0u) {
            --resume_grace_frames_;
        }

        // Auto-pause only on genuine focus loss (not during the brief resume transition).
        if (screen_ == UiScreen::InGameHud && resume_grace_frames_ == 0u &&
            !platform_->is_focused()) {
            pause_run();
        }

        if (input.was_key_pressed(Key::Escape)) {
            if (screen_ == UiScreen::InGameHud) {
                pause_run();
            } else if (screen_ == UiScreen::PauseOverlay) {
                resume_from_pause();
            } else if (simulation_->metrics().phase == RunPhase::Paused) {
                // Returning from Settings/menus while a run is paused goes cleanly back to Pause.
                screen_ = UiScreen::PauseOverlay;
            }
        }

        if (!ui_wants_text && input.was_key_pressed(Key::R) &&
            (screen_ == UiScreen::InGameHud || screen_ == UiScreen::PauseOverlay)) {
            const ScenarioDefinition* active = simulation_->active_scenario();
            const bool manual_reload_only = (screen_ == UiScreen::InGameHud && active != nullptr &&
                                             active->weapon.magazine_size > 0u);
            if (!manual_reload_only) {
                simulation_->restart_run();
                screen_ = UiScreen::InGameHud;
                if (platform_) {
                    platform_->focus_window();
                }
                resume_grace_frames_ = 6;
                suppress_next_fire_ = true;
            }
        }

        const bool want_relative = (screen_ == UiScreen::InGameHud &&
                                    (platform_->is_focused() || resume_grace_frames_ > 0u));
        if (want_relative != relative_mouse_active_) {
            if (platform_->set_relative_mouse_mode(want_relative).ok()) {
                relative_mouse_active_ = want_relative;
            }
        }

        // During InGameHud all HUD windows use NoInputs, so never let stale ImGui mouse
        // capture lock out aiming/firing after resuming from the Pause menu.
        const InputSnapshot empty_input;
        InputSnapshot sim_input = input;
        if (suppress_next_fire_) {
            sim_input.mouse_dx = 0.0f;
            sim_input.mouse_dy = 0.0f;
            sim_input.mouse_down[static_cast<std::size_t>(MouseButton::Left)] = false;
            sim_input.mouse_pressed[static_cast<std::size_t>(MouseButton::Left)] = false;
            suppress_next_fire_ = false;
        }
        const bool pass_sim_input = (screen_ == UiScreen::InGameHud);
        simulation_->step(timing, pass_sim_input ? sim_input : empty_input, sim_events);

        // Update first-person weapon viewmodel recoil, sway, reload tilt, and muzzle flash.
        const float dt_f = static_cast<float>(dt_s);
        vm_recoil_ = std::max(0.0f, vm_recoil_ * std::exp(-16.0f * dt_f) - 0.15f * dt_f);
        vm_muzzle_flash_ = std::max(0.0f, vm_muzzle_flash_ - dt_f * 26.0f);
        const float target_sway_x =
            pass_sim_input ? math::clamp(sim_input.mouse_dx * 0.00018f, -0.025f, 0.025f) : 0.0f;
        const float target_sway_y =
            pass_sim_input ? math::clamp(sim_input.mouse_dy * 0.00018f, -0.020f, 0.020f) : 0.0f;
        const float sway_blend = std::min(1.0f, dt_f * 14.0f);
        vm_sway_x_ += (target_sway_x - vm_sway_x_) * sway_blend;
        vm_sway_y_ += (target_sway_y - vm_sway_y_) * sway_blend;
        const float target_reload = simulation_->metrics().reloading ? 1.0f : 0.0f;
        vm_reload_tilt_ += (target_reload - vm_reload_tilt_) * std::min(1.0f, dt_f * 10.0f);

        if (audio_ && !sim_events.empty()) {
            audio_->handle_sim_events(sim_events);
        }

        hitmarker_alpha_ = std::max(0.0f, hitmarker_alpha_ - dt_f / kHitmarkerFadeSeconds);
        const bool is_tracking_mode = simulation_->metrics().mode == ScenarioMode::Tracking;
        for (const SimEvent& ev : sim_events) {
            if (ev.type == SimEvent::Type::ShotFired) {
                if (is_tracking_mode) {
                    vm_recoil_ = std::min(0.35f, vm_recoil_ + 0.12f);
                    vm_muzzle_flash_ = std::max(vm_muzzle_flash_, 0.45f);
                } else {
                    vm_recoil_ = std::min(1.0f, vm_recoil_ + 0.85f);
                    vm_muzzle_flash_ = 1.0f;
                }
            } else if (ev.type == SimEvent::Type::TrackingTickHit ||
                       ev.type == SimEvent::Type::TargetHit) {
                hitmarker_alpha_ = 1.0f;
                hitmarker_kill_ = false;
            } else if (ev.type == SimEvent::Type::TargetKilled) {
                hitmarker_alpha_ = 1.0f;
                hitmarker_kill_ = true;
            } else if (ev.type == SimEvent::Type::RunCompleted) {
                if (const auto summary = simulation_->last_run_summary(); summary.has_value()) {
                    if (Status st = stats_store_->record_run(*summary); !st.ok()) {
                        push_toast("Stats save failed: " + st.message());
                    }
                }
                screen_ = UiScreen::PostRunSummary;
            }
        }

        // Expire toast notifications.
        toast_strings.clear();
        std::size_t write = 0;
        for (std::size_t i = 0; i < toasts_.size(); ++i) {
            toasts_[i].remaining_s -= dt_f;
            if (toasts_[i].remaining_s > 0.0f) {
                toast_strings.push_back(toasts_[i].text);
                if (write != i) {
                    toasts_[write] = std::move(toasts_[i]);
                }
                ++write;
            }
        }
        toasts_.resize(write);

        if (!platform_->is_minimized()) {
            const RendererStats rstats = renderer_->stats();
            const auto last_summary = simulation_->last_run_summary();

            UiFrameState ui_state;
            ui_state.screen = screen_;
            ui_state.timing = &timing;
            ui_state.renderer_stats = &rstats;
            ui_state.live_metrics = &simulation_->metrics();
            ui_state.active_scenario = simulation_->active_scenario();
            ui_state.post_run_summary = last_summary.has_value() ? &(*last_summary) : nullptr;
            ui_state.playlist_state = &playlist_state_;
            ui_state.scenarios = scenarios_;
            ui_state.playlists = playlists_;
            ui_state.config = &config_;
            ui_state.stats_store = stats_store_.get();
            ui_state.toast_messages = toast_strings;
            ui_state.available_resolutions = available_resolutions_;
            ui_state.current_framebuffer_extent = last_extent_;
            ui_state.native_display_extent = native_display_extent_;
            ui_state.hitmarker_alpha = hitmarker_alpha_;
            ui_state.hitmarker_kill = hitmarker_kill_;

            ui_->begin_frame();
            ui_->build_frame(ui_state, ui_actions);
            ui_->end_frame();

            const SceneFrame scene = build_scene_frame();
            if (!options_.screenshot_path.empty()) {
                const std::uint64_t target_frame =
                    options_.smoke_test_frames > 1u ? (options_.smoke_test_frames - 1u) : 2u;
                if (frame_index == target_frame) {
                    renderer_->request_frame_capture(options_.screenshot_path);
                }
            }
            if (Status rst = renderer_->render_frame(scene); !rst.ok()) {
                std::cerr << "[renderer] " << rst.message() << "\n";
                running_ = false;
                break;
            }

            handle_ui_actions(ui_actions);
        }

        ++frame_index;
        if (frame_pacer_) {
            frame_pacer_->pace(frame_start_tp, config_.video.max_fps);
        }
        if (options_.smoke_test_frames > 0u && frame_index >= options_.smoke_test_frames) {
            const double elapsed_ms = std::chrono::duration<double, std::milli>(
                                          std::chrono::steady_clock::now() - loop_start_tp)
                                          .count();
            const double avg_fps = elapsed_ms > 1.0e-3
                                       ? (static_cast<double>(frame_index) / (elapsed_ms * 1.0e-3))
                                       : 0.0;
            const PresentMode active_pm = renderer_->stats().active_present_mode;
            const char* pm_str = "immediate";
            if (active_pm == PresentMode::Mailbox) {
                pm_str = "mailbox";
            } else if (active_pm == PresentMode::Fifo) {
                pm_str = "fifo";
            }
            std::cout << "[smoke] frames=" << frame_index << " elapsed_ms=" << elapsed_ms
                      << " avg_fps=" << avg_fps << " max_fps=" << config_.video.max_fps
                      << " present_mode=" << pm_str << "\n";
            std::cout.flush();
            running_ = false;
            break;
        }
    }

    return 0;
}

void Application::shutdown() {
    if (!initialized_ && !platform_ && !renderer_ && !ui_ && !audio_) {
        return;
    }

    if (initialized_ && options_.smoke_test_frames == 0u && options_.screenshot_path.empty()) {
        config_dirty_ = true;
        flush_config_to_disk();
    }

    if (renderer_) {
        renderer_->wait_idle();
    }
    frame_pacer_.reset();
    if (ui_) {
        ui_->shutdown();
        ui_.reset();
    }
    if (renderer_) {
        renderer_->shutdown();
        renderer_.reset();
    }
    if (audio_) {
        audio_->shutdown();
        audio_.reset();
    }
    if (platform_) {
        if (relative_mouse_active_) {
            (void)platform_->set_relative_mouse_mode(false);
            relative_mouse_active_ = false;
        }
        platform_->shutdown();
        platform_.reset();
    }
    arena_cache_.clear();
    viewmodel_models_.clear();
    sphere_target_parts_.clear();
    capsule_target_parts_.clear();
    custom_target_models_.clear();
    custom_models_by_handle_.clear();
    initialized_ = false;
    running_ = false;
}

} // namespace aim::app
