#pragma once

#include "ui_style.hpp"

#include <vector>

namespace aim::ui {

void render_main_menu(UiViewContext& ctx, const UiFrameState& state, std::vector<UiAction>& out);
void render_scenario_browser(UiViewContext& ctx, const UiFrameState& state,
                             std::vector<UiAction>& out);
void render_stats_history(UiViewContext& ctx, const UiFrameState& state,
                          std::vector<UiAction>& out);

} // namespace aim::ui
