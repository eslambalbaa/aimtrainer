#include "ui_hud_views.hpp"

#include "ui_shell.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>

namespace aim::ui {

void render_playlist_runner(const UiViewContext& ctx, const UiFrameState& state,
                            std::vector<UiAction>& out) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(ctx.s(440.0f), 0.0f),
                                        ImVec2(ctx.s(540.0f), vp->Size.y * 0.85f));
    if (!ImGui::Begin("##PlaylistProgress", nullptr,
                      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("PLAYLIST");
    if (state.playlist_state != nullptr && state.playlist_state->active) {
        const PlaylistRunState& ps = *state.playlist_state;
        ctx.push_font_safe(ctx.font_heading);
        ImGui::TextUnformatted(ps.playlist_name.c_str());
        ctx.pop_font_safe(ctx.font_heading);
        ctx.push_font_safe(ctx.font_mono);
        ImGui::Text("Drill %zu / %zu  (Run %u / %u)", ps.entry_index + 1, ps.total_entries,
                    ps.current_repeat + 1, std::max(1u, ps.total_repeats));
        ctx.pop_font_safe(ctx.font_mono);
        ImGui::Spacing();
        push_accent_button(kPalette.cyan);
        if (ImGui::Button("Start / Next Drill", ImVec2(ctx.s(200.0f), ctx.s(40.0f)))) {
            emit_simple(out, UiAction::Type::AdvancePlaylist);
        }
        pop_accent_button();
        ImGui::SameLine();
    }
    if (ImGui::Button("Back to Menu", ImVec2(ctx.s(140.0f), ctx.s(40.0f)))) {
        emit_simple(out, UiAction::Type::AbortToMenu);
    }
    ImGui::End();
}

void render_in_game_hud(UiViewContext& ctx, const UiFrameState& state) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* bg_draw = ImGui::GetBackgroundDrawList();
    const math::vec2 center{vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f};

    const CrosshairConfig default_xhair;
    const CrosshairConfig& xhair =
        state.config != nullptr ? state.config->crosshair : default_xhair;
    const bool on_target = state.live_metrics != nullptr && state.live_metrics->crosshair_on_target;
    draw_crosshair_and_hitmarker(bg_draw, center, xhair, state.hitmarker_alpha,
                                 state.hitmarker_kill, on_target);

    constexpr ImGuiWindowFlags kHudFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;

    float top_pill_bottom_y = vp->Pos.y + ctx.s(18.0f);
    // Top-center glass telemetry pill with JetBrains Mono KPIs.
    if (state.live_metrics != nullptr) {
        const LiveMetrics& m = *state.live_metrics;
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + ctx.s(18.0f)),
                                ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.78f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ctx.s(22.0f), ctx.s(10.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, ctx.s(14.0f));
        if (ImGui::Begin("##HudTopPill", nullptr, kHudFlags)) {
            const auto metric_col = [&](const char* label, const char* value, const ImVec4& col) {
                ImGui::BeginGroup();
                ImGui::TextDisabled("%s", label);
                ctx.push_font_safe(ctx.font_mono_large);
                ImGui::TextColored(col, "%s", value);
                ctx.pop_font_safe(ctx.font_mono_large);
                ImGui::EndGroup();
            };

            const std::string timer = format_timer_mmss(m.time_remaining_s);
            char score_buf[32]{};
            std::snprintf(score_buf, sizeof(score_buf), "%.0f", m.score);

            const float acc_val = (m.mode == ScenarioMode::Tracking) ? m.time_on_target_percent()
                                                                     : m.accuracy_percent();
            char acc_buf[32]{};
            std::snprintf(acc_buf, sizeof(acc_buf), "%.1f%%", static_cast<double>(acc_val));

            char kills_buf[32]{};
            std::snprintf(kills_buf, sizeof(kills_buf), "%u", m.kills);

            const float col_gap = ctx.s(28.0f);
            metric_col("TIME", timer.c_str(), kPalette.cyan);
            ImGui::SameLine(0.0f, col_gap);
            metric_col("SCORE", score_buf, kPalette.text_primary);
            ImGui::SameLine(0.0f, col_gap);
            metric_col(m.mode == ScenarioMode::Tracking ? "ToT" : "ACC", acc_buf,
                       acc_val >= 85.0f ? kPalette.mint : kPalette.text_secondary);
            if (m.mode != ScenarioMode::Tracking) {
                ImGui::SameLine(0.0f, col_gap);
                metric_col("KILLS", kills_buf, kPalette.coral);
            }
            top_pill_bottom_y = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
        }
        ImGui::End();
        ImGui::PopStyleVar(2);

        // Active playlist progress pill (top-left) when running a playlist.
        if (state.playlist_state != nullptr && state.playlist_state->active) {
            const PlaylistRunState& ps = *state.playlist_state;
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + ctx.s(18.0f), vp->Pos.y + ctx.s(18.0f)),
                                    ImGuiCond_Always, ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowBgAlpha(0.72f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ctx.s(14.0f), ctx.s(8.0f)));
            if (ImGui::Begin("##PlaylistBadge", nullptr, kHudFlags)) {
                ImGui::TextDisabled("%s", ps.playlist_name.c_str());
                ctx.push_font_safe(ctx.font_mono);
                ImGui::TextColored(kPalette.cyan, "DRILL %zu/%zu  (RUN %u/%u)", ps.entry_index + 1,
                                   ps.total_entries, ps.current_repeat + 1,
                                   std::max(1u, ps.total_repeats));
                ctx.pop_font_safe(ctx.font_mono);
            }
            ImGui::End();
            ImGui::PopStyleVar();
        }

        // Center countdown badge during Countdown phase.
        if (m.phase == RunPhase::Countdown && m.countdown_remaining_s > 0.0f) {
            const int val = static_cast<int>(std::ceil(m.countdown_remaining_s));
            char buf[16]{};
            std::snprintf(buf, sizeof(buf), "%d", val);
            const float cd_offset = ctx.s(84.0f);
            const float cd_radius = ctx.s(34.0f);
            bg_draw->AddCircleFilled(ImVec2(center.x, center.y - cd_offset), cd_radius,
                                     to_u32(kPalette.sidebar_bg, 0.78f), 32);
            bg_draw->AddCircle(ImVec2(center.x, center.y - cd_offset), cd_radius,
                               to_u32(kPalette.cyan, 0.88f), 32, std::max(2.0f, ctx.s(2.0f)));

            ImGui::SetNextWindowPos(ImVec2(center.x, center.y - cd_offset), ImGuiCond_Always,
                                    ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowBgAlpha(0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            if (ImGui::Begin("##Countdown", nullptr, kHudFlags)) {
                ctx.push_font_safe(ctx.font_title);
                ImGui::TextColored(kPalette.cyan, "%s", buf);
                ctx.pop_font_safe(ctx.font_title);
            }
            ImGui::End();
            ImGui::PopStyleVar();
        }

        // Optional magazine/reload indicator.
        if (m.magazine_capacity > 0u) {
            ImGui::SetNextWindowPos(
                ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y - ctx.s(42.0f)),
                ImGuiCond_Always, ImVec2(0.5f, 1.0f));
            ImGui::SetNextWindowBgAlpha(0.75f);
            if (ImGui::Begin("##AmmoPill", nullptr, kHudFlags)) {
                ctx.push_font_safe(ctx.font_mono);
                if (m.reloading) {
                    ImGui::TextColored(kPalette.amber, "RELOADING...");
                } else {
                    ImGui::Text("AMMO %u / %u", m.ammo_in_magazine, m.magazine_capacity);
                }
                ctx.pop_font_safe(ctx.font_mono);
            }
            ImGui::End();
        }
    }

    // Top-right monospace performance telemetry pill (drops below top pill on narrow screens).
    const bool show_fps = state.config == nullptr || state.config->video.show_fps_overlay;
    const bool show_graph = state.config != nullptr && state.config->video.show_frametime_graph;
    if (state.timing != nullptr && (show_fps || show_graph)) {
        const float perf_y = vp->Size.x < ctx.s(960.0f) ? (top_pill_bottom_y + ctx.s(8.0f))
                                                        : (vp->Pos.y + ctx.s(18.0f));
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - ctx.s(18.0f), perf_y),
                                ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.72f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ctx.s(14.0f), ctx.s(8.0f)));
        if (ImGui::Begin("##PerfBadge", nullptr, kHudFlags)) {
            if (show_fps) {
                ctx.push_font_safe(ctx.font_mono);
                ImGui::TextColored(kPalette.mint, "%.0f FPS",
                                   static_cast<double>(state.timing->fps_instant));
                ImGui::SameLine();
                ImGui::TextDisabled("|  %.2f ms", static_cast<double>(state.timing->frame_time_ms));
                ctx.pop_font_safe(ctx.font_mono);
            }
            if (show_graph && ctx.frame_history_count > 1u) {
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const ImVec2 sz(ctx.s(176.0f), ctx.s(46.0f));
                ctx.fill_ordered_frame_samples(ctx.frame_samples_scratch);
                draw_sparkline(ImGui::GetWindowDrawList(), p, sz, ctx.frame_samples_scratch,
                               to_u32(kPalette.cyan, 0.94f), to_u32(kPalette.chart_bg),
                               ctx.ui_scale, ctx.sparkline_norm_scratch);
                ImGui::Dummy(sz);
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }

    // Subtle bottom-left control hints while in active HUD.
    if (state.screen == UiScreen::InGameHud) {
        const bool has_magazine =
            state.active_scenario != nullptr && state.active_scenario->weapon.magazine_size > 0u;
        ImGui::SetNextWindowPos(
            ImVec2(vp->Pos.x + ctx.s(18.0f), vp->Pos.y + vp->Size.y - ctx.s(18.0f)),
            ImGuiCond_Always, ImVec2(0.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.45f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ctx.s(12.0f), ctx.s(6.0f)));
        if (ImGui::Begin("##HudHints", nullptr, kHudFlags)) {
            ctx.push_font_safe(ctx.font_mono);
            ImGui::TextDisabled(has_magazine ? "ESC Pause  |  R Reload  |  V Weapon"
                                             : "ESC Pause  |  R Restart  |  V Weapon");
            ctx.pop_font_safe(ctx.font_mono);
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
}

void render_modal_backdrop(float alpha) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(vp->Size, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, with_alpha(kPalette.backdrop, alpha));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    constexpr ImGuiWindowFlags kBackdropFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing;
    ImGui::Begin("##ModalBackdrop", nullptr, kBackdropFlags);
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void render_pause_overlay(const UiViewContext& ctx, const UiFrameState& state,
                          std::vector<UiAction>& out) {
    render_modal_backdrop(0.70f);
    const ImGuiViewport* vp = ImGui::GetMainViewport();

    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(ctx.s(390.0f), 0.0f),
                                        ImVec2(ctx.s(450.0f), vp->Size.y * 0.85f));
    if (!ImGui::Begin("##PausedModal", nullptr,
                      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("PAUSED");
    if (state.active_scenario != nullptr) {
        ctx.push_font_safe(ctx.font_heading);
        ImGui::TextWrapped("%s", state.active_scenario->name.c_str());
        ctx.pop_font_safe(ctx.font_heading);
        ImGui::Spacing();
    }
    const float btn_h = ctx.s(40.0f);
    push_accent_button(kPalette.cyan);
    if (ImGui::Button("Resume  (Esc)", ImVec2(-1.0f, btn_h))) {
        emit_simple(out, UiAction::Type::ResumeRun);
    }
    pop_accent_button();
    if (ImGui::Button("Restart Drill  (R)", ImVec2(-1.0f, btn_h))) {
        emit_simple(out, UiAction::Type::RestartRun);
    }

    if (state.config != nullptr) {
        AppConfig pause_cfg = *state.config;
        bool pause_changed = false;
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        pause_changed |=
            ImGui::Checkbox("Show Weapon Viewmodel (V)", &pause_cfg.video.viewmodel_enabled);
        if (pause_cfg.video.viewmodel_enabled) {
            ImGui::SetNextItemWidth(-1.0f);
            pause_changed |= combo_weapon_option("##PauseWeapon", pause_cfg.video.viewmodel_weapon);
        }
        ImGui::TextDisabled("Arena Map");
        ImGui::SetNextItemWidth(-1.0f);
        pause_changed |= combo_arena_option("##PauseArena", pause_cfg.video.selected_arena);
        if (pause_changed) {
            UiAction act;
            act.type = UiAction::Type::UpdateConfig;
            act.updated_config = pause_cfg;
            out.push_back(std::move(act));
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
    }

    if (ImGui::Button("Settings", ImVec2(-1.0f, btn_h))) {
        emit_nav(out, UiScreen::Settings);
    }
    if (ImGui::Button("Exit to Browser", ImVec2(-1.0f, btn_h))) {
        emit_simple(out, UiAction::Type::AbortToMenu);
    }
    ImGui::End();
}

void render_post_run_summary(UiViewContext& ctx, const UiFrameState& state,
                             std::vector<UiAction>& out) {
    render_modal_backdrop(0.66f);
    const ImGuiViewport* vp = ImGui::GetMainViewport();

    const float max_modal_w = std::min(vp->Size.x - ctx.s(40.0f), ctx.s(640.0f));
    const float min_modal_w = std::min(max_modal_w, ctx.s(480.0f));
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(min_modal_w, 0.0f),
                                        ImVec2(max_modal_w, vp->Size.y * 0.88f));
    if (!ImGui::Begin("##RunCompleteModal", nullptr,
                      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                          ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }

    ImGui::TextDisabled("RUN COMPLETE");
    if (state.playlist_state != nullptr && state.playlist_state->active) {
        const PlaylistRunState& ps = *state.playlist_state;
        ImGui::SameLine(0.0f, ctx.s(12.0f));
        ctx.push_font_safe(ctx.font_mono);
        ImGui::TextColored(kPalette.cyan, "%s  |  Drill %zu/%zu (Run %u/%u)",
                           ps.playlist_name.c_str(), ps.entry_index + 1, ps.total_entries,
                           ps.current_repeat + 1, std::max(1u, ps.total_repeats));
        ctx.pop_font_safe(ctx.font_mono);
    }
    ImGui::Spacing();

    if (state.post_run_summary != nullptr) {
        const RunSummary& r = *state.post_run_summary;
        render_mode_badge(ctx, r.mode);
        ImGui::Spacing();
        ctx.push_font_safe(ctx.font_title);
        ImGui::TextWrapped("%s", r.scenario_name.c_str());
        ctx.pop_font_safe(ctx.font_title);

        bool is_new_pb = false;
        if (state.stats_store != nullptr) {
            ctx.sync_stats_cache(state.stats_store);
            if (!ctx.post_run_cache_valid || ctx.post_run_cache_scenario_id != r.scenario_id ||
                ctx.post_run_cache_epoch != r.epoch_seconds ||
                ctx.post_run_cache_score != r.final_score) {
                const auto all_runs = state.stats_store->query_runs(r.scenario_id, 10000);
                double prior_best = 0.0;
                bool had_prior = false;
                if (all_runs.size() > 1u) {
                    for (std::size_t i = 0; i + 1u < all_runs.size(); ++i) {
                        if (!had_prior || all_runs[i].final_score > prior_best) {
                            prior_best = all_runs[i].final_score;
                            had_prior = true;
                        }
                    }
                }
                ctx.post_run_is_new_pb =
                    (r.final_score > 0.0) && (!had_prior || r.final_score > prior_best + 1.0e-3);

                ctx.post_run_recent_scores.clear();
                const std::size_t start = all_runs.size() > 25u ? all_runs.size() - 25u : 0u;
                ctx.post_run_recent_scores.reserve(all_runs.size() - start);
                for (std::size_t i = start; i < all_runs.size(); ++i) {
                    ctx.post_run_recent_scores.push_back(
                        static_cast<float>(all_runs[i].final_score));
                }

                ctx.post_run_cache_scenario_id = r.scenario_id;
                ctx.post_run_cache_epoch = r.epoch_seconds;
                ctx.post_run_cache_score = r.final_score;
                ctx.post_run_cache_valid = true;
            }
            is_new_pb = ctx.post_run_is_new_pb;
        } else {
            ctx.post_run_recent_scores.clear();
        }

        ctx.push_font_safe(ctx.font_mono_large);
        ImGui::TextColored(kPalette.cyan, "SCORE  %.1f", r.final_score);
        ctx.pop_font_safe(ctx.font_mono_large);
        if (is_new_pb) {
            ImGui::SameLine();
            ImGui::TextColored(kPalette.mint, "   NEW PERSONAL BEST!");
        }
        ImGui::Separator();
        ImGui::Spacing();

        ctx.push_font_safe(ctx.font_mono);
        if (r.mode == ScenarioMode::Tracking) {
            ImGui::Text("Time on Target: %.1f%%", static_cast<double>(r.time_on_target_percent));
        } else {
            const std::string ttk_str = format_ttk(r.average_ttk_ms);
            ImGui::TextWrapped("Accuracy: %.1f%% (%u/%u)   |   Kills: %u   |   Avg TTK: %s",
                               static_cast<double>(r.accuracy_percent), r.shots_hit, r.shots_fired,
                               r.kills, ttk_str.c_str());
        }
        ImGui::TextDisabled("cm/360: %.1f   |   FOV: %.1f deg", static_cast<double>(r.cm_per_360),
                            static_cast<double>(r.fov_degrees));
        ctx.pop_font_safe(ctx.font_mono);

        if (!ctx.post_run_recent_scores.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("Recent Score Trend (%zu runs)", ctx.post_run_recent_scores.size());
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 sz(ImGui::GetContentRegionAvail().x, ctx.s(112.0f));
            draw_sparkline(ImGui::GetWindowDrawList(), p, sz, ctx.post_run_recent_scores,
                           to_u32(kPalette.mint), to_u32(kPalette.chart_bg), ctx.ui_scale,
                           ctx.sparkline_norm_scratch);
            ImGui::Dummy(sz);
        }
    }

    ImGui::Spacing();
    const bool in_playlist = state.playlist_state != nullptr && state.playlist_state->active;
    const int btn_count = in_playlist ? 3 : 2;
    const float btn_gap = ImGui::GetStyle().ItemSpacing.x;
    const float btn_w = std::max(ctx.s(120.0f), (ImGui::GetContentRegionAvail().x -
                                                 btn_gap * static_cast<float>(btn_count - 1)) /
                                                    static_cast<float>(btn_count));
    const float btn_h = ctx.s(40.0f);

    push_accent_button(kPalette.cyan);
    if (ImGui::Button("Play Again", ImVec2(btn_w, btn_h))) {
        emit_simple(out, UiAction::Type::RestartRun);
    }
    pop_accent_button();
    if (in_playlist) {
        ImGui::SameLine();
        push_accent_button(kPalette.mint);
        if (ImGui::Button("Next in Playlist", ImVec2(btn_w, btn_h))) {
            emit_simple(out, UiAction::Type::AdvancePlaylist);
        }
        pop_accent_button();
    }
    ImGui::SameLine();
    if (ImGui::Button("Scenario Browser", ImVec2(btn_w, btn_h))) {
        emit_simple(out, UiAction::Type::AbortToMenu);
    }
    ImGui::End();
}

} // namespace aim::ui
