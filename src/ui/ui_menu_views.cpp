#include "ui_menu_views.hpp"

#include "ui_shell.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aim::ui {

void render_main_menu(UiViewContext& ctx, const UiFrameState& state, std::vector<UiAction>& out) {
    if (!begin_app_shell(ctx, UiScreen::MainMenu, state, out)) {
        return;
    }

    ctx.push_font_safe(ctx.font_title);
    ImGui::TextUnformatted("Training Dashboard");
    ctx.pop_font_safe(ctx.font_title);
    ImGui::TextDisabled("Pick a map, weapon, and drill to start training.");
    ImGui::Dummy(ImVec2(0.0f, ctx.s(8.0f)));

    // Quick Arena & Weapon Loadout bar right on the Dashboard (auto-sizes & wraps cleanly).
    if (state.config != nullptr) {
        AppConfig quick_cfg = *state.config;
        bool quick_changed = false;
        if (ImGui::BeginChild("##QuickLoadout", ImVec2(0.0f, 0.0f),
                              ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                              ImGuiWindowFlags_NoScrollbar)) {
            const float avail_row_w = ImGui::GetContentRegionAvail().x;
            const float arena_w =
                std::min(ctx.s(235.0f), std::max(ctx.s(140.0f), avail_row_w * 0.45f));
            const float weapon_w =
                std::min(ctx.s(215.0f), std::max(ctx.s(140.0f), avail_row_w * 0.40f));
            const bool wrap_weapon_row = avail_row_w < ctx.s(660.0f);

            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("ARENA");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(arena_w);
            quick_changed |= combo_arena_option("##DashArena", quick_cfg.video.selected_arena);
            if (!wrap_weapon_row) {
                ImGui::SameLine(0.0f, ctx.s(18.0f));
            }
            quick_changed |= ImGui::Checkbox("Show Weapon (V)", &quick_cfg.video.viewmodel_enabled);
            if (quick_cfg.video.viewmodel_enabled) {
                ImGui::SameLine(0.0f, ctx.s(14.0f));
                ImGui::SetNextItemWidth(weapon_w);
                quick_changed |=
                    combo_weapon_option("##DashWeapon", quick_cfg.video.viewmodel_weapon);
            }
        }
        ImGui::EndChild();
        if (quick_changed) {
            UiAction act;
            act.type = UiAction::Type::UpdateConfig;
            act.updated_config = quick_cfg;
            out.push_back(std::move(act));
        }
        ImGui::Dummy(ImVec2(0.0f, ctx.s(8.0f)));
    }

    // Featured drills section header with quick link to the full catalog.
    ctx.push_font_safe(ctx.font_heading);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Featured Drills");
    ctx.pop_font_safe(ctx.font_heading);
    ImGui::SameLine();
    const float browse_btn_w = ctx.s(190.0f);
    ImGui::SetCursorPosX(
        std::max(ImGui::GetCursorPosX(),
                 ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - browse_btn_w));
    char browse_lbl[48]{};
    std::snprintf(browse_lbl, sizeof(browse_lbl), "Browse All %zu Drills", state.scenarios.size());
    if (ImGui::Button(browse_lbl, ImVec2(browse_btn_w, ctx.s(32.0f)))) {
        emit_nav(out, UiScreen::ScenarioBrowser);
    }
    ImGui::Dummy(ImVec2(0.0f, ctx.s(4.0f)));

    const float avail_w = ImGui::GetContentRegionAvail().x;
    const int cols = avail_w >= ctx.s(860.0f) ? 3 : 2;
    const std::size_t max_featured = cols == 3 ? 9u : 8u;
    const float gap = ctx.s(14.0f);
    const float card_w = (avail_w - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    const float card_h = ctx.s(248.0f);
    const float btn_h = ctx.s(34.0f);
    const float pad_y = ImGui::GetStyle().WindowPadding.y;
    const float stats_h = ImGui::GetTextLineHeight() + ctx.s(6.0f);
    const float footer_reserve = btn_h + stats_h + ctx.s(12.0f);

    std::size_t idx = 0;
    for (const ScenarioDefinition& sc : state.scenarios) {
        if (idx > 0 && (idx % static_cast<std::size_t>(cols)) != 0) {
            ImGui::SameLine(0.0f, gap);
        }
        ImGui::PushID(sc.id.c_str());
        const ImVec2 card_pos = ImGui::GetCursorScreenPos();
        if (ImGui::BeginChild("##Card", ImVec2(card_w, card_h), ImGuiChildFlags_Borders,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            // Mode-colored top accent stripe.
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(card_pos.x + 1.0f, card_pos.y + 1.0f),
                ImVec2(card_pos.x + card_w - 1.0f, card_pos.y + ctx.s(4.5f)),
                mode_accent_u32(sc.mode, 0.92f), 4.0f);

            ImGui::Dummy(ImVec2(0.0f, ctx.s(2.0f)));
            render_mode_badge(ctx, sc.mode);
            ImGui::SameLine(0.0f, ctx.s(8.0f));
            ImGui::AlignTextToFramePadding();
            ctx.push_font_safe(ctx.font_mono);
            ImGui::TextDisabled("%.0fs", static_cast<double>(sc.duration_seconds));
            ctx.pop_font_safe(ctx.font_mono);

            ctx.push_font_safe(ctx.font_heading);
            ImGui::TextWrapped("%s", sc.name.c_str());
            ctx.pop_font_safe(ctx.font_heading);

            // Clip description to an integer number of whole text lines so long wrapped copy
            // never slices a line horizontally or overlaps the stats footer / Launch button.
            const float line_h = ImGui::GetTextLineHeightWithSpacing();
            const float avail_desc =
                std::max(line_h, ImGui::GetContentRegionAvail().y - footer_reserve);
            const float whole_lines =
                std::max(1.0f, std::floor((avail_desc + ImGui::GetStyle().ItemSpacing.y) / line_h));
            const float desc_h = std::min(avail_desc, whole_lines * line_h);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            if (ImGui::BeginChild("##Desc", ImVec2(0.0f, desc_h), 0,
                                  ImGuiWindowFlags_NoScrollbar |
                                      ImGuiWindowFlags_NoScrollWithMouse |
                                      ImGuiWindowFlags_NoInputs)) {
                ImGui::PushStyleColor(ImGuiCol_Text, kPalette.text_muted);
                ImGui::TextWrapped("%s", sc.description.c_str());
                ImGui::PopStyleColor();
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();

            const float btn_y = card_h - pad_y - btn_h;
            const float stats_y = btn_y - stats_h - ctx.s(4.0f);
            ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), stats_y));
            if (state.stats_store != nullptr) {
                const ScenarioAggregateStats& agg = ctx.cached_aggregate(state.stats_store, sc.id);
                ctx.push_font_safe(ctx.font_mono);
                if (agg.total_runs > 0) {
                    ImGui::TextDisabled("PB %.0f  |  AVG %.0f  |  %u RUNS", agg.best_score,
                                        agg.average_score, agg.total_runs);
                } else {
                    ImGui::TextDisabled("NO RUNS RECORDED YET");
                }
                ctx.pop_font_safe(ctx.font_mono);
            }

            ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), btn_y));
            push_accent_button(mode_accent_color(sc.mode));
            if (ImGui::Button("Launch Drill", ImVec2(-1.0f, btn_h))) {
                emit_simple(out, UiAction::Type::SelectScenario, sc.id);
            }
            pop_accent_button();
        }
        ImGui::EndChild();
        ImGui::PopID();
        ++idx;
        if (idx >= max_featured) {
            break;
        }
    }

    ImGui::Dummy(ImVec2(0.0f, ctx.s(18.0f)));
    ctx.push_font_safe(ctx.font_heading);
    ImGui::TextUnformatted("Starter Playlists");
    ctx.pop_font_safe(ctx.font_heading);
    ImGui::Spacing();

    const float pl_btn_w = ctx.s(160.0f);
    const float pl_btn_h = ctx.s(36.0f);
    for (const PlaylistDefinition& pl : state.playlists) {
        ImGui::PushID(pl.id.c_str());
        if (ImGui::BeginChild("##PlRow", ImVec2(0.0f, 0.0f),
                              ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            const float text_w =
                std::max(ctx.s(140.0f), ImGui::GetContentRegionAvail().x - pl_btn_w - ctx.s(18.0f));
            ImGui::BeginGroup();
            ctx.push_font_safe(ctx.font_heading);
            ImGui::TextUnformatted(pl.name.c_str());
            ctx.pop_font_safe(ctx.font_heading);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
            ImGui::TextDisabled("%zu drill(s)  |  %s", pl.entries.size(), pl.description.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndGroup();

            const float group_h = ImGui::GetItemRectSize().y;
            ImGui::SameLine();
            ImGui::SetCursorPosX(
                std::max(ImGui::GetCursorPosX(),
                         ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - pl_btn_w));
            if (group_h > pl_btn_h) {
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (group_h - pl_btn_h) * 0.5f);
            }
            push_accent_button(kPalette.cyan);
            if (ImGui::Button("Start Playlist", ImVec2(pl_btn_w, pl_btn_h))) {
                emit_simple(out, UiAction::Type::StartPlaylist, pl.id);
            }
            pop_accent_button();
        }
        ImGui::EndChild();
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0.0f, ctx.s(16.0f)));

    end_app_shell();
}

void render_scenario_browser(UiViewContext& ctx, const UiFrameState& state,
                             std::vector<UiAction>& out) {
    if (!begin_app_shell(ctx, UiScreen::ScenarioBrowser, state, out)) {
        return;
    }

    ctx.push_font_safe(ctx.font_title);
    ImGui::TextUnformatted("Scenarios & Playlists");
    ctx.pop_font_safe(ctx.font_title);
    ImGui::Spacing();

    if (ImGui::BeginTabBar("##BrowserTabs")) {
        if (ImGui::BeginTabItem("Scenarios")) {
            ImGui::Spacing();
            const float filter_avail_w = ImGui::GetContentRegionAvail().x;
            const float search_w =
                std::min(ctx.s(320.0f), std::max(ctx.s(180.0f), filter_avail_w * 0.42f));
            ImGui::SetNextItemWidth(search_w);
            ImGui::InputTextWithHint("##Search", "Search name, tag, or description...",
                                     ctx.search_buffer.data(), ctx.search_buffer.size());

            const bool wrap_filters = filter_avail_w < ctx.s(780.0f);
            if (!wrap_filters) {
                ImGui::SameLine();
            }

            const auto mode_pill = [&](const char* label, std::optional<ScenarioMode> m) {
                const bool selected = (ctx.mode_filter == m);
                if (selected) {
                    push_accent_button(m.has_value() ? mode_accent_color(*m) : kPalette.cyan);
                }
                if (ImGui::Button(label)) {
                    ctx.mode_filter = m;
                }
                if (selected) {
                    pop_accent_button();
                }
                ImGui::SameLine();
            };
            mode_pill("All", std::nullopt);
            mode_pill("Clicking", ScenarioMode::Clicking);
            mode_pill("Tracking", ScenarioMode::Tracking);
            mode_pill("Switching", ScenarioMode::Switching);

            if (ImGui::Button("Reload JSON")) {
                emit_simple(out, UiAction::Type::ReloadScenarios);
            }
            ImGui::Spacing();

            const float list_w = ImGui::GetContentRegionAvail().x * 0.44f;
            const std::string_view query(ctx.search_buffer.data());
            std::vector<const ScenarioDefinition*> filtered;
            filtered.reserve(state.scenarios.size());
            const ScenarioDefinition* selected_scenario = nullptr;
            for (const ScenarioDefinition& sc : state.scenarios) {
                if (matches_scenario_filter(sc, query, ctx.mode_filter)) {
                    filtered.push_back(&sc);
                    if (ctx.selected_scenario_id == sc.id) {
                        selected_scenario = &sc;
                    }
                }
            }
            // Auto-select first matching scenario whenever the active filter hides the old one.
            if (selected_scenario == nullptr && !filtered.empty()) {
                selected_scenario = filtered.front();
                ctx.selected_scenario_id = selected_scenario->id;
            }

            if (ImGui::BeginChild("##ScenarioList", ImVec2(list_w, 0.0f),
                                  ImGuiChildFlags_Borders)) {
                for (const ScenarioDefinition* sp : filtered) {
                    const ScenarioDefinition& sc = *sp;
                    const bool is_sel = (ctx.selected_scenario_id == sc.id);
                    ImGui::PushID(sc.id.c_str());
                    const float row_h = ctx.s(38.0f);
                    if (ImGui::Selectable("##row", is_sel, 0, ImVec2(0.0f, row_h))) {
                        ctx.selected_scenario_id = sc.id;
                        selected_scenario = &sc;
                    }
                    const ImVec2 row_min = ImGui::GetItemRectMin();
                    const ImVec2 row_max = ImGui::GetItemRectMax();
                    const float row_mid_y = (row_min.y + row_max.y) * 0.5f;
                    ImDrawList* dl = ImGui::GetWindowDrawList();

                    const float dot_radius = 4.5f * ctx.ui_scale;
                    const float dot_cx = row_min.x + ctx.s(12.0f) + dot_radius;
                    dl->AddCircleFilled(ImVec2(dot_cx, row_mid_y), dot_radius,
                                        mode_accent_u32(sc.mode, 1.0f), 16);

                    char dur_buf[24]{};
                    std::snprintf(dur_buf, sizeof(dur_buf), "%.0fs",
                                  static_cast<double>(sc.duration_seconds));
                    ImFont* mono = ctx.font_mono != nullptr ? ctx.font_mono : ImGui::GetFont();
                    const float mono_sz = mono->FontSize;
                    const ImVec2 dur_sz = mono->CalcTextSizeA(
                        mono_sz, std::numeric_limits<float>::max(), 0.0f, dur_buf);
                    const float dur_x = row_max.x - ctx.s(12.0f) - dur_sz.x;
                    const float dur_y = row_mid_y - dur_sz.y * 0.5f;
                    dl->AddText(mono, mono_sz, ImVec2(dur_x, dur_y),
                                ImGui::GetColorU32(ImGuiCol_TextDisabled), dur_buf);

                    ImFont* body = ctx.font_body != nullptr ? ctx.font_body : ImGui::GetFont();
                    const float body_sz = body->FontSize;
                    const float label_x = dot_cx + dot_radius + ctx.s(10.0f);
                    const float label_y = row_mid_y - body_sz * 0.5f;
                    const ImVec4 label_clip(label_x, row_min.y,
                                            std::max(label_x, dur_x - ctx.s(8.0f)), row_max.y);
                    dl->AddText(body, body_sz, ImVec2(label_x, label_y),
                                ImGui::GetColorU32(ImGuiCol_Text), sc.name.c_str(), nullptr, 0.0f,
                                &label_clip);
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();

            ImGui::SameLine(0.0f, ctx.s(14.0f));
            if (ImGui::BeginChild("##ScenarioDetail", ImVec2(0.0f, 0.0f),
                                  ImGuiChildFlags_Borders)) {
                if (selected_scenario != nullptr) {
                    render_mode_badge(ctx, selected_scenario->mode);
                    ImGui::SameLine(0.0f, ctx.s(10.0f));
                    ImGui::AlignTextToFramePadding();
                    ctx.push_font_safe(ctx.font_mono);
                    ImGui::TextDisabled("DURATION %.0fs",
                                        static_cast<double>(selected_scenario->duration_seconds));
                    ctx.pop_font_safe(ctx.font_mono);
                    ImGui::Dummy(ImVec2(0.0f, ctx.s(6.0f)));

                    ctx.push_font_safe(ctx.font_title);
                    ImGui::TextWrapped("%s", selected_scenario->name.c_str());
                    ctx.pop_font_safe(ctx.font_title);
                    ImGui::TextWrapped("%s", selected_scenario->description.c_str());

                    if (!selected_scenario->tags.empty()) {
                        ImGui::Spacing();
                        render_tag_pills(ctx, selected_scenario->tags);
                    }

                    if (state.stats_store != nullptr) {
                        const ScenarioAggregateStats& agg =
                            ctx.cached_aggregate(state.stats_store, selected_scenario->id);
                        const std::string best_ttk_str = format_ttk(agg.best_ttk_ms);
                        ImGui::Spacing();
                        ImGui::Separator();
                        ImGui::Spacing();
                        ctx.push_font_safe(ctx.font_mono);
                        ImGui::Text("RUNS %-4u   BEST %-8.1f   AVG %-8.1f", agg.total_runs,
                                    agg.best_score, agg.average_score);
                        ImGui::Text("BEST ACC %.1f%%   |   BEST TTK %s",
                                    static_cast<double>(agg.best_accuracy_percent),
                                    best_ttk_str.c_str());
                        ctx.pop_font_safe(ctx.font_mono);
                    }

                    ImGui::Dummy(ImVec2(0.0f, ctx.s(16.0f)));
                    push_accent_button(mode_accent_color(selected_scenario->mode));
                    if (ImGui::Button("Play Scenario", ImVec2(ctx.s(220.0f), ctx.s(44.0f)))) {
                        emit_simple(out, UiAction::Type::SelectScenario, selected_scenario->id);
                    }
                    pop_accent_button();
                } else {
                    ImGui::TextDisabled("No scenarios match the current filter.");
                }
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Playlists")) {
            ImGui::Spacing();
            if (ImGui::Button("Reload JSON")) {
                emit_simple(out, UiAction::Type::ReloadScenarios);
            }
            ImGui::Spacing();
            for (const PlaylistDefinition& pl : state.playlists) {
                ImGui::PushID(pl.id.c_str());
                if (ImGui::BeginChild("##PlCard", ImVec2(0.0f, 0.0f),
                                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) {
                    ctx.push_font_safe(ctx.font_heading);
                    ImGui::TextUnformatted(pl.name.c_str());
                    ctx.pop_font_safe(ctx.font_heading);
                    ImGui::TextWrapped("%s", pl.description.c_str());
                    ImGui::Spacing();
                    for (const PlaylistEntry& entry : pl.entries) {
                        const std::string_view display_name =
                            scenario_name_or_id(state.scenarios, entry.scenario_id);
                        ImGui::BulletText("%.*s (x%u)", static_cast<int>(display_name.size()),
                                          display_name.data(), entry.play_count);
                    }
                    ImGui::Spacing();
                    push_accent_button(kPalette.cyan);
                    if (ImGui::Button("Start Playlist", ImVec2(ctx.s(176.0f), ctx.s(36.0f)))) {
                        emit_simple(out, UiAction::Type::StartPlaylist, pl.id);
                    }
                    pop_accent_button();
                }
                ImGui::EndChild();
                ImGui::Spacing();
                ImGui::PopID();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    end_app_shell();
}

void render_stats_history(UiViewContext& ctx, const UiFrameState& state,
                          std::vector<UiAction>& out) {
    if (!begin_app_shell(ctx, UiScreen::StatsHistory, state, out)) {
        return;
    }

    ctx.push_font_safe(ctx.font_title);
    ImGui::TextUnformatted("Stats & Progression");
    ctx.pop_font_safe(ctx.font_title);
    ImGui::Spacing();

    if (state.stats_store == nullptr) {
        ImGui::TextDisabled("Stats store is unavailable.");
        end_app_shell();
        return;
    }

    const bool stats_id_exists = std::any_of(
        state.scenarios.begin(), state.scenarios.end(),
        [&ctx](const ScenarioDefinition& sc) { return sc.id == ctx.stats_scenario_id; });
    if ((!stats_id_exists || ctx.stats_scenario_id.empty()) && !state.scenarios.empty()) {
        ctx.stats_scenario_id = state.scenarios[0].id;
    }

    const std::string preview_name(scenario_name_or_id(state.scenarios, ctx.stats_scenario_id));
    ImGui::SetNextItemWidth(ctx.s(280.0f));
    if (ImGui::BeginCombo("Scenario", preview_name.c_str())) {
        for (const ScenarioDefinition& sc : state.scenarios) {
            ImGui::PushID(sc.id.c_str());
            const bool sel = (ctx.stats_scenario_id == sc.id);
            if (ImGui::Selectable(sc.name.c_str(), sel)) {
                ctx.stats_scenario_id = sc.id;
            }
            if (sel) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Export CSV")) {
        emit_simple(out, UiAction::Type::ExportStatsCsv);
    }

    ImGui::Spacing();
    const ScenarioAggregateStats& agg =
        ctx.cached_aggregate(state.stats_store, ctx.stats_scenario_id);
    const std::string best_ttk_str = format_ttk(agg.best_ttk_ms);
    ctx.push_font_safe(ctx.font_mono);
    ImGui::TextWrapped(
        "RUNS %u   |   BEST %.1f   |   AVG %.1f   |   BEST ACC %.1f%%   |   BEST TTK %s",
        agg.total_runs, agg.best_score, agg.average_score,
        static_cast<double>(agg.best_accuracy_percent), best_ttk_str.c_str());
    ctx.pop_font_safe(ctx.font_mono);

    if (!ctx.history_scenario_cache_valid ||
        ctx.history_cache_scenario_id != ctx.stats_scenario_id) {
        const auto runs = state.stats_store->query_runs(ctx.stats_scenario_id, 100);
        ctx.history_scores.clear();
        ctx.history_accs.clear();
        ctx.history_scores.reserve(runs.size());
        ctx.history_accs.reserve(runs.size());
        for (const RunSummary& r : runs) {
            ctx.history_scores.push_back(static_cast<float>(r.final_score));
            ctx.history_accs.push_back(r.mode == ScenarioMode::Tracking ? r.time_on_target_percent
                                                                        : r.accuracy_percent);
        }
        ctx.history_cache_scenario_id = ctx.stats_scenario_id;
        ctx.history_scenario_cache_valid = true;
    }

    ImGui::Spacing();
    const float chart_gap = ctx.s(16.0f);
    const float chart_w =
        std::max(ctx.s(240.0f), (ImGui::GetContentRegionAvail().x - chart_gap) * 0.5f);
    const float chart_h = ctx.s(184.0f);
    const float spark_h = ctx.s(120.0f);
    if (ImGui::BeginChild("##ScoreChart", ImVec2(chart_w, chart_h), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar)) {
        ImGui::TextDisabled("Score Progression");
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 sz(
            ImGui::GetContentRegionAvail().x,
            std::min(spark_h, std::max(ctx.s(64.0f), ImGui::GetContentRegionAvail().y)));
        draw_sparkline(ImGui::GetWindowDrawList(), p, sz, ctx.history_scores, to_u32(kPalette.cyan),
                       to_u32(kPalette.chart_bg), ctx.ui_scale, ctx.sparkline_norm_scratch);
        ImGui::Dummy(sz);
    }
    ImGui::EndChild();
    ImGui::SameLine(0.0f, chart_gap);
    if (ImGui::BeginChild("##AccChart", ImVec2(0.0f, chart_h), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar)) {
        ImGui::TextDisabled("Accuracy / ToT %% Progression");
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 sz(
            ImGui::GetContentRegionAvail().x,
            std::min(spark_h, std::max(ctx.s(64.0f), ImGui::GetContentRegionAvail().y)));
        draw_sparkline(ImGui::GetWindowDrawList(), p, sz, ctx.history_accs, to_u32(kPalette.mint),
                       to_u32(kPalette.chart_bg), ctx.ui_scale, ctx.sparkline_norm_scratch);
        ImGui::Dummy(sz);
    }
    ImGui::EndChild();

    ImGui::Spacing();
    ctx.push_font_safe(ctx.font_heading);
    ImGui::TextUnformatted("Recent Runs");
    ctx.pop_font_safe(ctx.font_heading);
    const float table_h = std::max(ctx.s(220.0f), ImGui::GetContentRegionAvail().y);
    if (ImGui::BeginTable("##RecentRunsTable", 5,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                          ImVec2(0.0f, table_h))) {
        ImGui::TableSetupColumn("Scenario");
        ImGui::TableSetupColumn("Score");
        ImGui::TableSetupColumn("Acc / ToT");
        ImGui::TableSetupColumn("Kills");
        ImGui::TableSetupColumn("Avg TTK");
        ImGui::TableHeadersRow();

        if (!ctx.history_recent_cache_valid) {
            ctx.history_recent_runs = state.stats_store->query_recent_runs(50);
            ctx.history_recent_cache_valid = true;
        }
        for (const RunSummary& r : ctx.history_recent_runs) {
            ImGui::TableNextRow();
            if (ImGui::TableNextColumn()) {
                ImGui::TextUnformatted(r.scenario_name.c_str());
            }
            if (ImGui::TableNextColumn()) {
                ctx.push_font_safe(ctx.font_mono);
                ImGui::Text("%.1f", r.final_score);
                ctx.pop_font_safe(ctx.font_mono);
            }
            if (ImGui::TableNextColumn()) {
                ctx.push_font_safe(ctx.font_mono);
                const float acc = r.mode == ScenarioMode::Tracking ? r.time_on_target_percent
                                                                   : r.accuracy_percent;
                ImGui::Text("%.1f%%", static_cast<double>(acc));
                ctx.pop_font_safe(ctx.font_mono);
            }
            if (ImGui::TableNextColumn()) {
                ctx.push_font_safe(ctx.font_mono);
                if (r.mode == ScenarioMode::Tracking && r.kills == 0u) {
                    ImGui::TextDisabled("-");
                } else {
                    ImGui::Text("%u", r.kills);
                }
                ctx.pop_font_safe(ctx.font_mono);
            }
            if (ImGui::TableNextColumn()) {
                ctx.push_font_safe(ctx.font_mono);
                const std::string ttk_str = format_ttk(r.average_ttk_ms);
                ImGui::TextUnformatted(ttk_str.c_str());
                ctx.pop_font_safe(ctx.font_mono);
            }
        }
        ImGui::EndTable();
    }

    end_app_shell();
}

} // namespace aim::ui
