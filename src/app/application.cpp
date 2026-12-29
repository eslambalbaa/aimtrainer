#include "application.hpp"

#include "core/content_catalog.hpp"

#include "config_io.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <string_view>
#include <utility>

namespace aim::app {
namespace {

inline constexpr float kHotReloadIntervalSeconds = 0.25f;
inline constexpr float kHitmarkerFadeSeconds = 0.14f;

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
        if (is_valid_arena_selection(options_.initial_arena)) {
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

    if (Status st = scene_assets_.load_initial_assets(*asset_loader_, *renderer_, *simulation_,
                                                      paths_.assets_dir, resolve_arena_id(nullptr));
        !st.ok()) {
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

std::string Application::resolve_arena_id(const ScenarioDefinition* scenario) const {
    if (!config_.video.selected_arena.empty() && config_.video.selected_arena != kAutoArenaId) {
        return config_.video.selected_arena;
    }
    if (scenario != nullptr && !scenario->arena.model_asset.empty()) {
        return std::string(arena_id_from_asset_path(scenario->arena.model_asset));
    }
    return std::string(kDefaultArenaId);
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
        if (!snd.ok()) {
            std::cerr << "[audio] Failed to load '" << full.string() << "': " << snd.error().message
                      << " (using procedural fallback)\n";
            return;
        }
        if (Status bst = audio_->bind_cue(cue, snd.value()); !bst.ok()) {
            std::cerr << "[audio] Failed to bind cue from '" << full.string()
                      << "': " << bst.message() << "\n";
        }
    };

    try_bind(AudioCue::Hit, config_.audio.hit_sound_asset);
    try_bind(AudioCue::Kill, config_.audio.kill_sound_asset);
    try_bind(AudioCue::Miss, config_.audio.miss_sound_asset);
    try_bind(AudioCue::CountdownTick, config_.audio.countdown_sound_asset);
    try_bind(AudioCue::UiClick, config_.audio.ui_click_sound_asset);
}

void Application::pause_run() {
    simulation_->set_paused(true);
    screen_ = UiScreen::PauseOverlay;
    resume_grace_frames_ = 0;
}

void Application::enter_in_game_hud(bool suppress_next_fire, std::uint32_t grace_frames) {
    screen_ = UiScreen::InGameHud;
    if (platform_) {
        platform_->focus_window();
    }
    // Brief grace period prevents Windows/SDL relative-mouse focus transitions from
    // spuriously re-triggering auto-pause, and optionally prevents button/key transitions
    // from firing a shot.
    resume_grace_frames_ = grace_frames;
    if (suppress_next_fire) {
        suppress_next_fire_ = true;
    }
}

bool Application::sync_framebuffer_and_swapchain() {
    bool changed = false;
    if (platform_ && renderer_ && simulation_) {
        const Extent2D fb_extent = platform_->framebuffer_extent();
        if (fb_extent.valid() && fb_extent != last_extent_) {
            last_extent_ = fb_extent;
            if (Status rst = renderer_->on_resize(fb_extent); !rst.ok()) {
                std::cerr << "[renderer] Resize failed: " << rst.message() << "\n";
                push_toast("Error: Renderer resize failed: " + rst.message());
            }
            simulation_->set_viewport_aspect(fb_extent.aspect_ratio());
            changed = true;
        }
    }
    if (renderer_ && ui_) {
        const std::uint64_t sc_gen = renderer_->swapchain_generation();
        if (sc_gen != last_swapchain_gen_) {
            last_swapchain_gen_ = sc_gen;
            ui_->on_swapchain_recreated(renderer_->ui_vulkan_context());
            changed = true;
        }
    }
    return changed;
}

UiFrameState Application::build_ui_frame_state(const FrameTiming& timing,
                                               const RendererStats& rstats,
                                               const RunSummary* post_run,
                                               std::span<const std::string> toasts) const {
    UiFrameState ui_state;
    ui_state.screen = screen_;
    ui_state.timing = &timing;
    ui_state.renderer_stats = &rstats;
    ui_state.live_metrics = &simulation_->metrics();
    ui_state.active_scenario = simulation_->active_scenario();
    ui_state.post_run_summary = post_run;
    ui_state.playlist_state = &playlist_state_;
    ui_state.scenarios = scenarios_;
    ui_state.playlists = playlists_;
    ui_state.config = &config_;
    ui_state.stats_store = stats_store_.get();
    ui_state.toast_messages = toasts;
    ui_state.available_resolutions = available_resolutions_;
    ui_state.current_framebuffer_extent = last_extent_;
    ui_state.native_display_extent = native_display_extent_;
    ui_state.hitmarker_alpha = hitmarker_alpha_;
    ui_state.hitmarker_kill = hitmarker_kill_;
    return ui_state;
}

void Application::resume_from_pause() {
    simulation_->set_paused(false);
    enter_in_game_hud(true);
}

bool Application::select_and_start_scenario(std::string_view scenario_id, bool start_immediately) {
    auto found = scenario_repo_->find_scenario(scenario_id);
    if (!found.ok()) {
        push_toast("Error: Scenario not found: " + std::string(scenario_id));
        return false;
    }
    scene_assets_.ensure_scenario_mesh_assets(*asset_loader_, *renderer_, *simulation_,
                                              paths_.assets_dir, found.value());
    scene_assets_.ensure_arena_loaded(*asset_loader_, *renderer_, paths_.assets_dir,
                                      resolve_arena_id(&found.value()));
    if (Status st = simulation_->load_scenario(found.value(), config_.aim, 0); !st.ok()) {
        push_toast("Error: Failed to load scenario: " + st.message());
        return false;
    }
    if (start_immediately) {
        simulation_->start_run();
        enter_in_game_hud(true);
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

Status Application::apply_updated_config(const AppConfig& next_cfg, bool save_immediately) {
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
        if (Status pst = renderer_->set_present_mode(config_.video.present_mode); !pst.ok()) {
            std::cerr << "[renderer] Present mode change failed: " << pst.message() << "\n";
            push_toast("Error: Present mode change failed: " + pst.message());
        }
    }
    if (display_changed && platform_) {
        if (Status dst = platform_->apply_display_settings(
                config_.video.window_mode, config_.video.width, config_.video.height);
            !dst.ok()) {
            push_toast("Error: Display change failed: " + dst.message());
        } else {
            native_display_extent_ = platform_->native_display_extent();
            available_resolutions_ = platform_->available_resolutions();
            (void)sync_framebuffer_and_swapchain();
            if (screen_ == UiScreen::InGameHud) {
                platform_->focus_window();
                resume_grace_frames_ = std::max(resume_grace_frames_, 12u);
            }
        }
    }
    if (arena_changed) {
        scene_assets_.ensure_arena_loaded(*asset_loader_, *renderer_, paths_.assets_dir,
                                          resolve_arena_id(simulation_->active_scenario()));
    }
    config_dirty_ = true;
    if (save_immediately) {
        return flush_config_to_disk();
    }
    config_save_delay_s_ = 0.45f;
    return Status::ok_status();
}

Status Application::flush_config_to_disk() {
    if (!config_dirty_) {
        return Status::ok_status();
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
    const Status st = save_app_config(paths_.config_path, to_save);
    config_dirty_ = false;
    config_save_delay_s_ = 0.0f;
    return st;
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
            enter_in_game_hud(true);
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
                const Status save_st =
                    apply_updated_config(*act.updated_config, act.force_save_config);
                if (act.force_save_config) {
                    if (save_st.ok()) {
                        push_toast("Settings saved");
                    } else {
                        std::cerr << "[config] " << save_st.message() << "\n";
                        push_toast("Error: Failed to save settings: " + save_st.message());
                    }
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
        const std::optional<RunSummary> last_summary =
            (screen_ == UiScreen::PostRunSummary) ? simulation_->last_run_summary() : std::nullopt;
        std::vector<UiAction> discard_actions;
        const UiFrameState ui_state = build_ui_frame_state(
            timing, rstats, last_summary.has_value() ? &(*last_summary) : nullptr, {});

        ui_->begin_frame();
        ui_->build_frame(ui_state, discard_actions);
        ui_->end_frame();

        const SceneFrame& scene =
            scene_builder_.build_scene_frame(scene_assets_, *simulation_, config_.video, screen_);
        if (Status rst = renderer_->render_frame(scene); !rst.ok()) {
            std::cerr << "[renderer] Startup frame failed: " << rst.message() << "\n";
        }
        renderer_->wait_idle();
    };

    // Render frame 0 while hidden so the window reveals with a complete frame instead of flashing.
    draw_once();
    platform_->show_window();

    if (sync_framebuffer_and_swapchain()) {
        draw_once();
    }

    if (screen_ == UiScreen::InGameHud) {
        enter_in_game_hud(false);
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

        (void)sync_framebuffer_and_swapchain();

        const Extent2D cur_native = platform_->native_display_extent();
        if (cur_native.valid() && cur_native != native_display_extent_) {
            native_display_extent_ = cur_native;
            available_resolutions_ = platform_->available_resolutions();
        }

        poll_hot_reload(static_cast<float>(dt_s));

        if (config_dirty_) {
            config_save_delay_s_ -= static_cast<float>(dt_s);
            if (config_save_delay_s_ <= 0.0f) {
                if (Status st = flush_config_to_disk(); !st.ok()) {
                    std::cerr << "[config] " << st.message() << "\n";
                    push_toast("Error: Failed to save settings: " + st.message());
                }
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
            if (Status st = apply_updated_config(toggled, true); !st.ok()) {
                std::cerr << "[config] " << st.message() << "\n";
                push_toast("Error: Failed to save settings: " + st.message());
            }
            push_toast(std::string("Display Mode: ") +
                       std::string(window_mode_label(config_.video.window_mode)));
        }

        // Quick hotkey (V) to show/hide weapon viewmodel anytime during gameplay or pause.
        if (!ui_wants_text && input.was_key_pressed(Key::V) &&
            (screen_ == UiScreen::InGameHud || screen_ == UiScreen::PauseOverlay)) {
            AppConfig toggled = config_;
            toggled.video.viewmodel_enabled = !toggled.video.viewmodel_enabled;
            if (Status st = apply_updated_config(toggled, true); !st.ok()) {
                std::cerr << "[config] " << st.message() << "\n";
                push_toast("Error: Failed to save settings: " + st.message());
            }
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
                enter_in_game_hud(true);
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
        const bool pass_sim_input = (screen_ == UiScreen::InGameHud);
        const InputSnapshot empty_input;
        InputSnapshot suppressed_input;
        const InputSnapshot* active_input = &empty_input;
        if (suppress_next_fire_) {
            suppress_next_fire_ = false;
            if (pass_sim_input) {
                suppressed_input = input;
                suppressed_input.mouse_dx = 0.0f;
                suppressed_input.mouse_dy = 0.0f;
                suppressed_input.mouse_down[static_cast<std::size_t>(MouseButton::Left)] = false;
                suppressed_input.mouse_pressed[static_cast<std::size_t>(MouseButton::Left)] = false;
                active_input = &suppressed_input;
            }
        } else if (pass_sim_input) {
            active_input = &input;
        }
        simulation_->step(timing, *active_input, sim_events);

        const float dt_f = static_cast<float>(dt_s);
        scene_builder_.update_viewmodel_dynamics(dt_f, *active_input, pass_sim_input,
                                                 simulation_->metrics(), sim_events);

        if (audio_ && !sim_events.empty()) {
            audio_->handle_sim_events(sim_events);
        }

        hitmarker_alpha_ = std::max(0.0f, hitmarker_alpha_ - dt_f / kHitmarkerFadeSeconds);
        for (const SimEvent& ev : sim_events) {
            if (ev.type == SimEvent::Type::TrackingTickHit ||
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
            const std::optional<RunSummary> last_summary = (screen_ == UiScreen::PostRunSummary)
                                                               ? simulation_->last_run_summary()
                                                               : std::nullopt;
            const UiFrameState ui_state = build_ui_frame_state(
                timing, rstats, last_summary.has_value() ? &(*last_summary) : nullptr,
                toast_strings);

            ui_->begin_frame();
            ui_->build_frame(ui_state, ui_actions);
            ui_->end_frame();

            const SceneFrame& scene = scene_builder_.build_scene_frame(scene_assets_, *simulation_,
                                                                       config_.video, screen_);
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
        if (Status st = flush_config_to_disk(); !st.ok()) {
            std::cerr << "[config] " << st.message() << "\n";
        }
    }

    if (renderer_) {
        renderer_->wait_idle();
    }
    frame_pacer_.reset();
    if (ui_) {
        ui_->shutdown();
        ui_.reset();
    }
    scene_assets_.clear();
    scene_builder_.reset();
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
    initialized_ = false;
    running_ = false;
}

} // namespace aim::app
