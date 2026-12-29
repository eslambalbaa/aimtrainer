#pragma once

#include "core/app_config.hpp"
#include "core/i_platform.hpp"
#include "core/i_renderer.hpp"
#include "core/i_scenario.hpp"
#include "core/i_simulation.hpp"
#include "core/i_stats.hpp"
#include "core/result.hpp"
#include "core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace aim {

enum class UiScreen : std::uint8_t {
    MainMenu = 0,
    ScenarioBrowser,
    PlaylistRunner,
    InGameHud,
    PauseOverlay,
    PostRunSummary,
    Settings,
    StatsHistory,
};

struct UiAction {
    enum class Type : std::uint8_t {
        None = 0,
        NavigateScreen,
        SelectScenario,
        StartPlaylist,
        AdvancePlaylist,
        RestartRun,
        ResumeRun,
        AbortToMenu,
        ReloadScenarios,
        UpdateConfig,
        ExportStatsCsv,
        RequestQuit,
    };

    Type type = Type::None;
    UiScreen target_screen = UiScreen::MainMenu;
    std::string target_id;
    std::optional<AppConfig> updated_config;
    bool force_save_config = false;
};

struct PlaylistRunState {
    bool active = false;
    std::string playlist_id;
    std::string playlist_name;
    std::size_t entry_index = 0;
    std::size_t total_entries = 0;
    std::uint32_t current_repeat = 0;
    std::uint32_t total_repeats = 0;
};

struct UiFrameState {
    UiScreen screen = UiScreen::MainMenu;
    const FrameTiming* timing = nullptr;
    const RendererStats* renderer_stats = nullptr;
    const LiveMetrics* live_metrics = nullptr;
    const ScenarioDefinition* active_scenario = nullptr;
    const RunSummary* post_run_summary = nullptr;
    const PlaylistRunState* playlist_state = nullptr;
    std::span<const ScenarioDefinition> scenarios;
    std::span<const PlaylistDefinition> playlists;
    const AppConfig* config = nullptr;
    const IStatsStore* stats_store = nullptr;
    std::span<const std::string> toast_messages;
    std::span<const DisplayResolution> available_resolutions;
    Extent2D current_framebuffer_extent{};
    Extent2D native_display_extent{};
    float hitmarker_alpha = 0.0f;
    bool hitmarker_kill = false;
};

// Decoupled UI contract: renders menus, live HUD, crosshair, and stats charts, and emits
// UiAction intents rather than mutating simulation, renderer, or scenario state directly.
class IUi : public NonCopyable {
public:
    virtual ~IUi() = default;

    virtual Status initialize(IPlatform& platform, IRenderer& renderer,
                              const std::filesystem::path& assets_dir) = 0;
    virtual void shutdown() = 0;

    virtual void begin_frame() = 0;
    virtual void build_frame(const UiFrameState& state, std::vector<UiAction>& out_actions) = 0;
    virtual void end_frame() = 0;

    // Called from IRenderer's UiRecordCallback inside the active Dynamic Rendering pass.
    virtual void record_draw_commands(void* vk_command_buffer) = 0;
    virtual void on_swapchain_recreated(const UiVulkanContext& ctx) = 0;

    [[nodiscard]] virtual bool wants_mouse_capture() const = 0;
    [[nodiscard]] virtual bool wants_keyboard_capture() const = 0;
    [[nodiscard]] virtual bool wants_text_input() const { return false; }
};

std::unique_ptr<IUi> create_ui();

} // namespace aim
