#pragma once

#include "core/app_config.hpp"
#include "core/i_assets.hpp"
#include "core/i_audio.hpp"
#include "core/i_movement.hpp"
#include "core/i_platform.hpp"
#include "core/i_renderer.hpp"
#include "core/i_scenario.hpp"
#include "core/i_simulation.hpp"
#include "core/i_stats.hpp"
#include "core/i_ui.hpp"
#include "core/result.hpp"

#include "frame_pacer.hpp"
#include "resource_locator.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aim::app {

struct LaunchOptions {
    std::uint64_t smoke_test_frames = 0;
    std::string initial_scenario_id;
    std::string initial_arena;
    std::string initial_weapon; // "rifle", "pistol", "minimal", "none"
    std::filesystem::path screenshot_path;
};

class Application final : public NonCopyable {
public:
    ~Application();

    Status initialize(const RuntimePaths& paths, const LaunchOptions& options);
    int run();
    void shutdown();

private:
    struct UploadedModelPart {
        MeshHandle mesh;
        MaterialHandle material;
        // True for untextured geometric target parts tinted by scenario color; false for
        // textured realistic models (e.g. tactical soldier) or dark frame joints.
        bool apply_target_tint = true;
        bool has_albedo_texture = false;
    };

    struct ToastEntry {
        std::string text;
        float remaining_s = 4.0f;
    };

    Status load_initial_assets();
    void bind_audio_cues();
    std::vector<UploadedModelPart> upload_model_asset(const ModelAsset& model,
                                                      bool target_tint_rules = false);
    void ensure_scenario_mesh_assets(const ScenarioDefinition& scenario);

    std::string resolve_arena_id(const ScenarioDefinition* scenario) const;
    void ensure_arena_loaded(std::string_view arena_id);
    EnvironmentLighting lighting_for_arena(std::string_view arena_id) const;

    void pause_run();
    void resume_from_pause();
    bool select_and_start_scenario(std::string_view scenario_id, bool start_immediately);
    void start_playlist(std::string_view playlist_id);
    void advance_playlist();
    void handle_ui_actions(const std::vector<UiAction>& actions);
    void apply_updated_config(const AppConfig& next_cfg, bool save_immediately = false);
    void flush_config_to_disk();
    void poll_hot_reload(float dt_seconds);
    void push_toast(std::string message);

    SceneFrame build_scene_frame() const;
    void render_startup_frame();

    RuntimePaths paths_;
    LaunchOptions options_;
    AppConfig config_;
    bool initialized_ = false;
    bool running_ = false;

    std::unique_ptr<IPlatform> platform_;
    std::unique_ptr<IAssetLoader> asset_loader_;
    std::unique_ptr<IRenderer> renderer_;
    std::unique_ptr<IUi> ui_;
    std::unique_ptr<IAudioEngine> audio_;
    std::unique_ptr<IMovementRegistry> movement_registry_;
    std::unique_ptr<IScenarioRepository> scenario_repo_;
    std::unique_ptr<ISimulation> simulation_;
    std::unique_ptr<IStatsStore> stats_store_;
    std::unique_ptr<FramePacer> frame_pacer_;

    std::unordered_map<std::string, std::vector<UploadedModelPart>> arena_cache_;
    std::string active_arena_id_ = "shooting_range";
    std::unordered_map<std::string, std::vector<UploadedModelPart>> viewmodel_models_;
    std::vector<UploadedModelPart> sphere_target_parts_;
    std::vector<UploadedModelPart> capsule_target_parts_;
    MaterialHandle target_material_;
    std::unordered_map<std::string, std::vector<UploadedModelPart>> custom_target_models_;
    std::unordered_map<std::uint32_t, std::vector<UploadedModelPart>> custom_models_by_handle_;

    std::vector<ScenarioDefinition> scenarios_;
    std::vector<PlaylistDefinition> playlists_;
    UiScreen screen_ = UiScreen::MainMenu;
    PlaylistRunState playlist_state_;
    std::optional<PlaylistDefinition> active_playlist_;

    Extent2D last_extent_{};
    Extent2D native_display_extent_{};
    std::vector<DisplayResolution> available_resolutions_;
    WindowMode last_fullscreen_mode_ = WindowMode::BorderlessFullscreen;
    std::uint64_t last_swapchain_gen_ = 0;
    bool relative_mouse_active_ = false;
    std::uint32_t resume_grace_frames_ = 0;
    bool suppress_next_fire_ = false;

    float hot_reload_accum_s_ = 0.0f;
    float hitmarker_alpha_ = 0.0f;
    bool hitmarker_kill_ = false;
    bool config_dirty_ = false;
    float config_save_delay_s_ = 0.0f;
    std::optional<std::string> cli_original_arena_;
    std::optional<std::string> cli_original_weapon_;
    std::optional<bool> cli_original_vm_enabled_;

    // First-person weapon viewmodel dynamics.
    float elapsed_s_ = 0.0f;
    float vm_recoil_ = 0.0f;
    float vm_muzzle_flash_ = 0.0f;
    float vm_sway_x_ = 0.0f;
    float vm_sway_y_ = 0.0f;
    float vm_reload_tilt_ = 0.0f;

    std::vector<ToastEntry> toasts_;
};

} // namespace aim::app
