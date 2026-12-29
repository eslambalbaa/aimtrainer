#pragma once

#include "core/app_config.hpp"
#include "core/i_platform.hpp"
#include "core/i_renderer.hpp"
#include "core/i_simulation.hpp"
#include "core/i_ui.hpp"
#include "core/result.hpp"

#include "scene_asset_cache.hpp"

#include <span>

namespace aim::app {

class SceneBuilder final : public NonCopyable {
public:
    void update_viewmodel_dynamics(float dt_seconds, const InputSnapshot& input, bool in_game_hud,
                                   const LiveMetrics& metrics,
                                   std::span<const SimEvent> sim_events) noexcept;

    [[nodiscard]] const SceneFrame& build_scene_frame(const SceneAssetCache& assets,
                                                      const ISimulation& simulation,
                                                      const VideoConfig& video_cfg,
                                                      UiScreen screen);

    void reset();

private:
    float elapsed_s_ = 0.0f;
    float vm_recoil_ = 0.0f;
    float vm_muzzle_flash_ = 0.0f;
    float vm_sway_x_ = 0.0f;
    float vm_sway_y_ = 0.0f;
    float vm_reload_tilt_ = 0.0f;

    SceneFrame reusable_frame_;
};

} // namespace aim::app
