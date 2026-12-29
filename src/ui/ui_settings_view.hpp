#pragma once

#include "ui_style.hpp"

#include <vector>

namespace aim::ui {

void render_settings(UiViewContext& ctx, const UiFrameState& state, std::vector<UiAction>& out);

} // namespace aim::ui
