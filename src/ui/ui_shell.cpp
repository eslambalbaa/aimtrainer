#include "ui_shell.hpp"

#include <algorithm>
#include <cstddef>

namespace aim::ui {

// Shared modern sidebar shell used across Dashboard, Scenarios, Stats, and Settings.
bool begin_app_shell(const UiViewContext& ctx, UiScreen active_screen, const UiFrameState& state,
                     std::vector<UiAction>& out) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    constexpr ImGuiWindowFlags kShellFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus;
    const bool open = ImGui::Begin("##AppShell", nullptr, kShellFlags);
    ImGui::PopStyleVar(3);
    if (!open) {
        ImGui::End();
        return false;
    }

    const float sidebar_w = ctx.s(248.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kPalette.sidebar_bg);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ctx.s(14.0f), ctx.s(14.0f)));
    if (ImGui::BeginChild("##Sidebar", ImVec2(sidebar_w, 0.0f), ImGuiChildFlags_Borders)) {
        ImGui::Dummy(ImVec2(0.0f, ctx.s(6.0f)));

        ctx.push_font_safe(ctx.font_heading);
        ImGui::TextColored(kPalette.cyan, "AIMTRAINER");
        ctx.pop_font_safe(ctx.font_heading);
        ImGui::Dummy(ImVec2(0.0f, ctx.s(12.0f)));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0f, ctx.s(10.0f)));

        const float btn_w = std::max(1.0f, ImGui::GetContentRegionAvail().x);
        const auto nav_item = [&](const char* label, UiScreen screen) {
            const bool active = (active_screen == screen);
            const ImVec2 btn_pos = ImGui::GetCursorScreenPos();
            const ImVec2 btn_sz(btn_w, ctx.s(40.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.06f, 0.5f));
            ImGui::PushStyleColor(ImGuiCol_Button, active ? with_alpha(kPalette.cyan, 0.20f)
                                                          : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_Border, active ? with_alpha(kPalette.cyan, 0.45f)
                                                          : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            if (ImGui::Button(label, btn_sz)) {
                emit_nav(out, screen);
            }
            ImGui::PopStyleColor(2);
            ImGui::PopStyleVar();
            if (active) {
                ImGui::GetWindowDrawList()->AddRectFilled(
                    ImVec2(btn_pos.x, btn_pos.y + ctx.s(7.0f)),
                    ImVec2(btn_pos.x + std::max(3.0f, ctx.s(3.5f)),
                           btn_pos.y + btn_sz.y - ctx.s(7.0f)),
                    to_u32(kPalette.cyan), 2.0f);
            }
        };

        nav_item("Dashboard", UiScreen::MainMenu);
        nav_item("Scenarios & Playlists", UiScreen::ScenarioBrowser);
        nav_item("Stats & Trends", UiScreen::StatsHistory);
        nav_item("Settings", UiScreen::Settings);

        if (state.live_metrics != nullptr && state.live_metrics->phase == RunPhase::Paused) {
            ImGui::Dummy(ImVec2(0.0f, ctx.s(10.0f)));
            push_accent_button(kPalette.mint);
            if (ImGui::Button("Resume Paused Drill", ImVec2(btn_w, ctx.s(38.0f)))) {
                emit_simple(out, UiAction::Type::ResumeRun);
            }
            pop_accent_button();
        }

        // Pin active sensitivity summary & Quit at bottom of sidebar.
        const float item_sp = ImGui::GetStyle().ItemSpacing.y;
        const float pad_y = ImGui::GetStyle().WindowPadding.y;
        const float mono_h =
            ctx.font_mono != nullptr ? ctx.font_mono->FontSize : ImGui::GetTextLineHeight();
        float footer_h =
            1.0f + item_sp + ctx.s(4.0f) + item_sp + ctx.s(4.0f) + item_sp + ctx.s(34.0f) + pad_y;
        if (state.config != nullptr) {
            footer_h += ImGui::GetTextLineHeight() + item_sp + mono_h + item_sp;
        }
        const float footer_y =
            std::max(ImGui::GetCursorPosY() + ctx.s(12.0f), ImGui::GetWindowHeight() - footer_h);
        ImGui::SetCursorPosY(footer_y);
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0f, ctx.s(4.0f)));
        if (state.config != nullptr) {
            ImGui::TextDisabled("ACTIVE PROFILE");
            ctx.push_font_safe(ctx.font_mono);
            ImGui::TextColored(kPalette.text_secondary, "%.1f cm/360 | %.0f FOV",
                               static_cast<double>(state.config->aim.cm_per_360),
                               static_cast<double>(state.config->aim.fov_degrees));
            ctx.pop_font_safe(ctx.font_mono);
        }
        ImGui::Dummy(ImVec2(0.0f, ctx.s(4.0f)));
        push_danger_button();
        if (ImGui::Button("Quit Desktop", ImVec2(btn_w, ctx.s(34.0f)))) {
            emit_simple(out, UiAction::Type::RequestQuit);
        }
        pop_danger_button();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kPalette.canvas_bg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ctx.s(28.0f), ctx.s(24.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::BeginChild("##MainCanvas", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    return true;
}

void end_app_shell() {
    ImGui::EndChild();
    ImGui::End();
}

void render_mode_badge(const UiViewContext& ctx, ScenarioMode mode) {
    const ImVec4 col = mode_accent_color(mode);
    const std::string_view lbl = mode_label(mode);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 txt_sz = ImGui::CalcTextSize(lbl.data(), lbl.data() + lbl.size());
    const float pad_x = ctx.s(8.0f);
    const float pad_y = ctx.s(3.0f);
    const ImVec2 box_sz(txt_sz.x + 2.0f * pad_x, txt_sz.y + 2.0f * pad_y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rounding = ctx.s(5.0f);
    dl->AddRectFilled(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y), mode_accent_u32(mode, 0.16f),
                      rounding);
    dl->AddRect(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y), mode_accent_u32(mode, 0.52f),
                rounding);
    dl->AddText(ImVec2(pos.x + pad_x, pos.y + pad_y), to_u32(col), lbl.data(),
                lbl.data() + lbl.size());
    ImGui::Dummy(box_sz);
}

void render_tag_pills(const UiViewContext& ctx, const std::vector<std::string>& tags) {
    if (tags.empty()) {
        return;
    }
    const float pad_x = ctx.s(8.0f);
    const float pad_y = ctx.s(3.0f);
    const float gap_x = ctx.s(6.0f);
    const float rounding = ctx.s(5.0f);
    const float max_x = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    for (std::size_t i = 0; i < tags.size(); ++i) {
        const std::string& tag = tags[i];
        const ImVec2 txt_sz = ImGui::CalcTextSize(tag.c_str());
        const ImVec2 box_sz(txt_sz.x + 2.0f * pad_x, txt_sz.y + 2.0f * pad_y);
        if (i > 0) {
            ImGui::SameLine(0.0f, gap_x);
            if (ImGui::GetCursorScreenPos().x + box_sz.x > max_x) {
                ImGui::NewLine();
            }
        }
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y),
                          to_u32(kPalette.border, 0.40f), rounding);
        dl->AddRect(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y), to_u32(kPalette.border, 0.85f),
                    rounding);
        dl->AddText(ImVec2(pos.x + pad_x, pos.y + pad_y), to_u32(kPalette.text_secondary),
                    tag.c_str());
        ImGui::Dummy(box_sz);
    }
}

void render_toasts(const UiViewContext& ctx, std::span<const std::string> toasts) {
    if (toasts.empty()) {
        return;
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float max_toast_w = std::min(vp->Size.x * 0.45f, ctx.s(420.0f));
    ImGui::SetNextWindowPos(
        ImVec2(vp->Pos.x + vp->Size.x - ctx.s(18.0f), vp->Pos.y + vp->Size.y - ctx.s(18.0f)),
        ImGuiCond_Always, ImVec2(1.0f, 1.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(max_toast_w, vp->Size.y * 0.4f));
    ImGui::SetNextWindowBgAlpha(0.92f);
    constexpr ImGuiWindowFlags kToastFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##Toasts", nullptr, kToastFlags)) {
        ImGui::PushTextWrapPos(max_toast_w - ImGui::GetStyle().WindowPadding.x * 2.0f);
        for (const std::string& msg : toasts) {
            ImVec4 col = kPalette.cyan;
            if (contains_case_insensitive(msg, "error") ||
                contains_case_insensitive(msg, "failed")) {
                col = kPalette.danger;
            } else if (contains_case_insensitive(msg, "warning") ||
                       contains_case_insensitive(msg, "invalid")) {
                col = kPalette.amber;
            }
            ImGui::PushStyleColor(ImGuiCol_Text, col);
            ImGui::TextWrapped("%s", msg.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
}

} // namespace aim::ui
