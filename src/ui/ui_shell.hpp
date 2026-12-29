#pragma once

#include "ui_style.hpp"

#include <span>
#include <string>
#include <vector>

namespace aim::ui {

bool begin_app_shell(const UiViewContext& ctx, UiScreen active_screen, const UiFrameState& state,
                     std::vector<UiAction>& out);
void end_app_shell();
void render_mode_badge(const UiViewContext& ctx, ScenarioMode mode);
void render_tag_pills(const UiViewContext& ctx, const std::vector<std::string>& tags);
void render_toasts(const UiViewContext& ctx, std::span<const std::string> toasts);

} // namespace aim::ui
