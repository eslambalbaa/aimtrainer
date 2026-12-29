#pragma once

#include "ui_style.hpp"

#include <vector>

namespace aim::ui {

void render_in_game_hud(UiViewContext& ctx, const UiFrameState& state);
void render_modal_backdrop(float alpha);
void render_pause_overlay(const UiViewContext& ctx, const UiFrameState& state,
                          std::vector<UiAction>& out);
void render_post_run_summary(UiViewContext& ctx, const UiFrameState& state,
                             std::vector<UiAction>& out);
void render_playlist_runner(const UiViewContext& ctx, const UiFrameState& state,
                            std::vector<UiAction>& out);

} // namespace aim::ui
