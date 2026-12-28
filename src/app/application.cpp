#include "application.hpp"

#include "config_io.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string_view>
#include <thread>
#include <utility>

namespace aim::app {
namespace {

inline constexpr float kHotReloadIntervalSeconds = 0.25f;
inline constexpr float kHitmarkerFadeSeconds = 0.14f;

bool should_tint_material(const MaterialData& mat) noexcept {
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

    platform_ = create_platform();
    WindowDesc win_desc;
    win_desc.title = "aimtrainer";
    win_desc.width = config_.video.width;
    win_desc.height = config_.video.height;
    win_desc.resizable = true;
    win_desc.borderless_fullscreen = config_.video.borderless_fullscreen;
    if (Status st = platform_->initialize(win_desc); !st.ok()) {
        return st;
    }

    asset_loader_ = create_asset_loader();

    renderer_ = create_renderer();
    RendererConfig rcfg;
    rcfg.present_mode = config_.video.present_mode;
    rcfg.msaa_samples = config_.video.msaa_samples;
    rcfg.enable_validation_layers = true;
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
    mat_handles.reserve(model.materials.size());
    mat_tint_flags.reserve(model.materials.size());
    for (const MaterialData& mat : model.materials) {
        auto created = renderer_->create_material(
            mat, resolve_tex(mat.albedo_texture_index), resolve_tex(mat.normal_texture_index),
            resolve_tex(mat.metallic_roughness_texture_index));
        mat_handles.push_back(created.ok() ? created.value() : MaterialHandle{});
        mat_tint_flags.push_back(target_tint_rules ? should_tint_material(mat) : true);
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
        if (mesh.material_index < mat_handles.size()) {
            mat_h = mat_handles[mesh.material_index];
            tint = mat_tint_flags[mesh.material_index];
        }
        parts.push_back({mesh_h.value(), mat_h, tint});
    }
    return parts;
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

    // Arena model: prefer exported Blender GLB, fall back seamlessly to procedural grid arena.
    const std::filesystem::path arena_glb = paths_.assets_dir / "models" / "arena_minimal.glb";
    if (std::filesystem::exists(arena_glb)) {
        auto loaded = asset_loader_->load_glb(arena_glb);
        if (loaded.ok()) {
            for (MaterialData& m : loaded.value().materials) {
                if (m.name == "ArenaWallMat" || m.name == "ArenaFloorMat") {
                    m.procedural_grid = true;
                }
            }
            arena_parts_ = upload_model_asset(loaded.value(), false);
        }
    }
    if (arena_parts_.empty()) {
        const ModelAsset fallback_arena = asset_loader_->generate_arena_room({12.0f, 6.0f, 14.0f});
        arena_parts_ = upload_model_asset(fallback_arena, false);
    }

    // Target sphere visual model (upload all submeshes so core + equatorial ring render together).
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
        sphere_target_parts_.push_back({uploaded.value(), target_material_, true});
    }

    // Target humanoid bot visual model (all submeshes: head, visor, armor chest, shoulders, legs).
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
        capsule_target_parts_.push_back({uploaded.value(), target_material_, true});
    }

    // Optional viewmodel GLB.
    const std::filesystem::path vm_glb = paths_.assets_dir / "models" / "viewmodel_minimal.glb";
    if (std::filesystem::exists(vm_glb)) {
        auto loaded = asset_loader_->load_glb(vm_glb);
        if (loaded.ok()) {
            viewmodel_parts_ = upload_model_asset(loaded.value(), false);
        }
    }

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

void Application::select_and_start_scenario(std::string_view scenario_id, bool start_immediately) {
    auto found = scenario_repo_->find_scenario(scenario_id);
    if (!found.ok()) {
        push_toast("Scenario not found: " + std::string(scenario_id));
        return;
    }
    ensure_scenario_mesh_assets(found.value());
    if (Status st = simulation_->load_scenario(found.value(), config_.aim, 0); !st.ok()) {
        push_toast("Failed to load scenario: " + st.message());
        return;
    }
    if (start_immediately) {
        simulation_->start_run();
        screen_ = UiScreen::InGameHud;
    }
}

void Application::start_playlist(std::string_view playlist_id) {
    auto found = scenario_repo_->find_playlist(playlist_id);
    if (!found.ok() || found.value().entries.empty()) {
        push_toast("Playlist unavailable: " + std::string(playlist_id));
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

    select_and_start_scenario(active_playlist_->entries[0].scenario_id, true);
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
    select_and_start_scenario(next_id, true);
}

void Application::apply_updated_config(const AppConfig& next_cfg) {
    const bool present_changed = next_cfg.video.present_mode != config_.video.present_mode;
    const bool fs_changed =
        next_cfg.video.borderless_fullscreen != config_.video.borderless_fullscreen;

    config_ = next_cfg;
    simulation_->update_aim_config(config_.aim);
    if (audio_) {
        audio_->apply_config(config_.audio);
    }
    if (present_changed) {
        (void)renderer_->set_present_mode(config_.video.present_mode);
    }
    if (fs_changed) {
        (void)platform_->set_borderless_fullscreen(config_.video.borderless_fullscreen);
    }
    (void)save_app_config(paths_.config_path, config_);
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
            break;
        case UiAction::Type::ResumeRun:
            simulation_->set_paused(false);
            screen_ = UiScreen::InGameHud;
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
                apply_updated_config(*act.updated_config);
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
            select_and_start_scenario(sid, false);
        }
    }
    for (const std::string& pid : ev.modified_playlist_ids) {
        push_toast("Hot-reloaded playlist: " + pid);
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
    frame.lighting.sun.direction = {-0.32f, -0.86f, -0.39f};
    frame.lighting.sun.intensity = 2.75f;
    frame.lighting.sun.color = {1.0f, 0.98f, 0.94f};
    frame.lighting.sky_ambient = {0.22f, 0.26f, 0.34f};
    frame.lighting.ground_ambient = {0.09f, 0.11f, 0.14f};
    frame.lighting.clear_color = {0.05f, 0.06f, 0.09f, 1.0f};
    frame.lighting.exposure = 1.08f;
    frame.lighting.point_lights = {
        PointLight{{0.0f, 9.5f, -5.0f}, 30.0f, {0.90f, 0.96f, 1.0f}, 22.0f},
        PointLight{{0.0f, 9.5f, 5.0f}, 30.0f, {0.95f, 0.96f, 1.0f}, 16.0f},
    };

    frame.opaque_instances.reserve(arena_parts_.size());
    for (const UploadedModelPart& part : arena_parts_) {
        RenderInstance inst;
        inst.mesh = part.mesh;
        inst.material = part.material;
        inst.model_matrix = math::mat4::identity();
        frame.opaque_instances.push_back(inst);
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

        if (t.shape == HitShapeType::Capsule) {
            const float radial = std::max(0.05f, t.radius) / 0.42f;
            const float vertical = std::max(0.1f, t.half_height + t.radius);
            visual_scale = {radial, vertical, radial};
        } else if (t.shape == HitShapeType::Sphere) {
            visual_scale = {t.radius, t.radius, t.radius};
        }

        // Pure high-HP tracking bots stay full health visually; killable multi-HP bots display
        // progressive damage tint + diegetic HP band in pbr.frag.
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
            frame.target_instances.push_back(inst);
        }
    }

    if (config_.video.viewmodel_enabled && screen_ == UiScreen::InGameHud &&
        !viewmodel_parts_.empty()) {
        const CameraState& cam = frame.camera;
        const math::vec3 vm_pos =
            cam.position + cam.right() * 0.22f - cam.up() * 0.20f + cam.forward() * 0.42f;
        const math::mat4 vm_mat = math::mat4::trs(vm_pos, cam.orientation(), {1.0f, 1.0f, 1.0f});
        for (const UploadedModelPart& part : viewmodel_parts_) {
            RenderInstance inst;
            inst.mesh = part.mesh;
            inst.material = part.material;
            inst.model_matrix = vm_mat;
            frame.viewmodel_instances.push_back(inst);
        }
    }

    return frame;
}

void Application::pace_frame(std::uint64_t frame_start_ns) const {
    if (config_.video.max_fps == 0u) {
        return;
    }
    const double target_ns = 1.0e9 / static_cast<double>(config_.video.max_fps);
    const std::uint64_t target_end_ns = frame_start_ns + static_cast<std::uint64_t>(target_ns);
    std::uint64_t now = platform_->now_ns();
    if (now >= target_end_ns) {
        return;
    }
    const std::uint64_t remaining_ns = target_end_ns - now;
    if (remaining_ns > 2'000'000ull) {
        std::this_thread::sleep_for(std::chrono::nanoseconds(remaining_ns - 1'500'000ull));
    }
    while (platform_->now_ns() < target_end_ns) {
        std::this_thread::yield();
    }
}

int Application::run() {
    if (!initialized_) {
        return 1;
    }

    const std::uint64_t start_ns = platform_->now_ns();
    std::uint64_t prev_ns = start_ns;
    std::uint64_t frame_index = 0;

    InputSnapshot input;
    std::vector<SimEvent> sim_events;
    std::vector<UiAction> ui_actions;
    std::vector<std::string> toast_strings;

    while (running_) {
        const std::uint64_t now_ns = platform_->now_ns();
        const std::uint64_t delta_ns = now_ns >= prev_ns ? (now_ns - prev_ns) : 0ull;
        const double dt_s = std::clamp(static_cast<double>(delta_ns) * 1.0e-9, 0.0, 0.1);
        prev_ns = now_ns;

        FrameTiming timing;
        timing.dt_seconds = dt_s;
        timing.elapsed_seconds =
            now_ns >= start_ns ? static_cast<double>(now_ns - start_ns) * 1.0e-9 : 0.0;
        timing.frame_index = frame_index;
        timing.timestamp_ns = now_ns;
        timing.frame_time_ms = static_cast<float>(dt_s * 1000.0);
        timing.fps_instant = dt_s > 1.0e-6 ? static_cast<float>(1.0 / dt_s) : 0.0f;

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

        // Sync UI backend if swapchain was rebuilt due to resize, present-mode, or OUT_OF_DATE.
        const std::uint64_t sc_gen = renderer_->swapchain_generation();
        if (sc_gen != last_swapchain_gen_) {
            last_swapchain_gen_ = sc_gen;
            ui_->on_swapchain_recreated(renderer_->ui_vulkan_context());
        }

        poll_hot_reload(static_cast<float>(dt_s));

        if (input.was_key_pressed(Key::F11)) {
            AppConfig toggled = config_;
            toggled.video.borderless_fullscreen = !toggled.video.borderless_fullscreen;
            apply_updated_config(toggled);
        }

        if (screen_ == UiScreen::InGameHud && !platform_->is_focused()) {
            simulation_->set_paused(true);
            screen_ = UiScreen::PauseOverlay;
        }

        if (input.was_key_pressed(Key::Escape)) {
            if (screen_ == UiScreen::InGameHud) {
                simulation_->set_paused(true);
                screen_ = UiScreen::PauseOverlay;
            } else if (screen_ == UiScreen::PauseOverlay) {
                simulation_->set_paused(false);
                screen_ = UiScreen::InGameHud;
            }
        }

        if (input.was_key_pressed(Key::R) &&
            (screen_ == UiScreen::InGameHud || screen_ == UiScreen::PauseOverlay)) {
            simulation_->restart_run();
            screen_ = UiScreen::InGameHud;
        }

        const bool want_relative = (screen_ == UiScreen::InGameHud && platform_->is_focused());
        if (want_relative != relative_mouse_active_) {
            if (platform_->set_relative_mouse_mode(want_relative).ok()) {
                relative_mouse_active_ = want_relative;
            }
        }

        const InputSnapshot empty_input;
        const bool pass_sim_input = (screen_ == UiScreen::InGameHud && !ui_->wants_mouse_capture());
        simulation_->step(timing, pass_sim_input ? input : empty_input, sim_events);

        if (audio_ && !sim_events.empty()) {
            audio_->handle_sim_events(sim_events);
        }

        hitmarker_alpha_ =
            std::max(0.0f, hitmarker_alpha_ - static_cast<float>(dt_s) / kHitmarkerFadeSeconds);
        for (const SimEvent& ev : sim_events) {
            if (ev.type == SimEvent::Type::TargetHit ||
                ev.type == SimEvent::Type::TrackingTickHit) {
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
            toasts_[i].remaining_s -= static_cast<float>(dt_s);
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
            ui_state.hitmarker_alpha = hitmarker_alpha_;
            ui_state.hitmarker_kill = hitmarker_kill_;

            ui_->begin_frame();
            ui_->build_frame(ui_state, ui_actions);
            ui_->end_frame();

            const SceneFrame scene = build_scene_frame();
            if (Status rst = renderer_->render_frame(scene); !rst.ok()) {
                std::cerr << "[renderer] " << rst.message() << "\n";
                running_ = false;
                break;
            }

            handle_ui_actions(ui_actions);
        }

        ++frame_index;
        if (options_.smoke_test_frames > 0u && frame_index >= options_.smoke_test_frames) {
            running_ = false;
            break;
        }

        pace_frame(now_ns);
    }

    return 0;
}

void Application::shutdown() {
    if (!initialized_ && !platform_ && !renderer_ && !ui_ && !audio_) {
        return;
    }

    if (initialized_) {
        (void)save_app_config(paths_.config_path, config_);
    }

    if (renderer_) {
        renderer_->wait_idle();
    }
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

    simulation_.reset();
    scenario_repo_.reset();
    movement_registry_.reset();
    stats_store_.reset();
    asset_loader_.reset();
    arena_parts_.clear();
    viewmodel_parts_.clear();
    sphere_target_parts_.clear();
    capsule_target_parts_.clear();
    custom_target_models_.clear();
    custom_models_by_handle_.clear();
    initialized_ = false;
    running_ = false;
}

} // namespace aim::app
