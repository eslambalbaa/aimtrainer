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
#include "scene_asset_cache.hpp"
#include "scene_builder.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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
    struct ToastEntry {
        std::string text;
        float remaining_s = 4.0f;
    };

    void bind_audio_cues();
    std::string resolve_arena_id(const ScenarioDefinition* scenario) const;

    void pause_run();
    void resume_from_pause();
    void enter_in_game_hud(bool suppress_next_fire, std::uint32_t grace_frames = 6u);
    bool sync_framebuffer_and_swapchain();
    UiFrameState build_ui_frame_state(const FrameTiming& timing, const RendererStats& rstats,
                                      const RunSummary* post_run,
                                      std::span<const std::string> toasts) const;
    bool select_and_start_scenario(std::string_view scenario_id, bool start_immediately);
    void start_playlist(std::string_view playlist_id);
    void advance_playlist();
    void handle_ui_actions(const std::vector<UiAction>& actions);
    Status apply_updated_config(const AppConfig& next_cfg, bool save_immediately = false);
    Status flush_config_to_disk();
    void poll_hot_reload(float dt_seconds);
    void push_toast(std::string message);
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

    SceneAssetCache scene_assets_;
    SceneBuilder scene_builder_;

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

    std::vector<ToastEntry> toasts_;
};

} // namespace aim::app
