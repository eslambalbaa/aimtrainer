#pragma once

#include "core/app_config.hpp"
#include "core/content_catalog.hpp"
#include "core/i_scenario.hpp"
#include "core/i_stats.hpp"
#include "core/i_ui.hpp"

#include "ui_helpers.hpp"

#include <imgui.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aim::ui {

struct UiPalette {
    ImVec4 cyan{0.13f, 0.83f, 0.93f, 1.0f};
    ImVec4 mint{0.06f, 0.82f, 0.56f, 1.0f};
    ImVec4 coral{0.98f, 0.52f, 0.24f, 1.0f};
    ImVec4 amber{0.98f, 0.78f, 0.22f, 1.0f};
    ImVec4 danger{0.92f, 0.26f, 0.30f, 1.0f};
    ImVec4 text_primary{0.95f, 0.97f, 0.99f, 1.0f};
    ImVec4 text_secondary{0.82f, 0.88f, 0.94f, 1.0f};
    ImVec4 text_muted{0.58f, 0.65f, 0.75f, 1.0f};
    ImVec4 sidebar_bg{0.043f, 0.056f, 0.082f, 0.98f};
    ImVec4 canvas_bg{0.055f, 0.072f, 0.102f, 0.86f};
    ImVec4 chart_bg{0.047f, 0.063f, 0.094f, 0.92f};
    ImVec4 border{0.17f, 0.22f, 0.30f, 0.85f};
    ImVec4 backdrop{0.024f, 0.035f, 0.059f, 0.68f};
};

inline constexpr UiPalette kPalette{};

struct UiViewContext {
    float ui_scale = 1.0f;

    ImFont* font_body = nullptr;
    ImFont* font_heading = nullptr;
    ImFont* font_title = nullptr;
    ImFont* font_mono = nullptr;
    ImFont* font_mono_large = nullptr;

    std::array<float, FrameTimeHistory::kCapacity> frame_history_samples{};
    std::size_t frame_history_write = 0;
    std::size_t frame_history_count = 0;
    std::vector<float> frame_samples_scratch;
    std::vector<float> sparkline_norm_scratch;

    const IStatsStore* cached_stats_store = nullptr;
    std::uint64_t cached_stats_revision = 0;
    bool stats_cache_valid = false;
    std::unordered_map<std::string, ScenarioAggregateStats> aggregate_cache;

    bool post_run_cache_valid = false;
    std::string post_run_cache_scenario_id;
    std::uint64_t post_run_cache_epoch = 0;
    double post_run_cache_score = 0.0;
    bool post_run_is_new_pb = false;
    std::vector<float> post_run_recent_scores;

    bool history_scenario_cache_valid = false;
    std::string history_cache_scenario_id;
    std::vector<float> history_scores;
    std::vector<float> history_accs;
    bool history_recent_cache_valid = false;
    std::vector<RunSummary> history_recent_runs;

    std::array<char, 128> search_buffer{};
    std::optional<ScenarioMode> mode_filter;
    std::string selected_scenario_id;
    std::string stats_scenario_id;
    std::optional<AppConfig> draft_config;

    [[nodiscard]] float s(float px) const noexcept { return std::round(px * ui_scale); }

    void push_font_safe(ImFont* font) const noexcept {
        if (font != nullptr) {
            ImGui::PushFont(font);
        }
    }

    void pop_font_safe(ImFont* font) const noexcept {
        if (font != nullptr) {
            ImGui::PopFont();
        }
    }

    void clear_fonts() noexcept {
        font_body = nullptr;
        font_heading = nullptr;
        font_title = nullptr;
        font_mono = nullptr;
        font_mono_large = nullptr;
    }

    void invalidate_stats_caches();
    void sync_stats_cache(const IStatsStore* store);
    [[nodiscard]] const ScenarioAggregateStats& cached_aggregate(const IStatsStore* store,
                                                                 const std::string& scenario_id);

    void push_frame_time(float frame_time_ms) noexcept;
    void fill_ordered_frame_samples(std::vector<float>& out) const;
};

[[nodiscard]] ImU32 to_im_col32(const math::vec4& c, float alpha_scale = 1.0f) noexcept;
[[nodiscard]] ImU32 to_u32(const ImVec4& c, float alpha_override = -1.0f) noexcept;
[[nodiscard]] ImVec4 with_alpha(const ImVec4& c, float alpha) noexcept;

void push_accent_button(const ImVec4& accent);
void pop_accent_button();
void push_danger_button();
void pop_danger_button();

[[nodiscard]] ImVec4 mode_accent_color(ScenarioMode mode) noexcept;
[[nodiscard]] ImU32 mode_accent_u32(ScenarioMode mode, float alpha = 1.0f) noexcept;

void emit_nav(std::vector<UiAction>& out, UiScreen target);
void emit_simple(std::vector<UiAction>& out, UiAction::Type type, std::string id = {});
[[nodiscard]] std::string_view scenario_name_or_id(std::span<const ScenarioDefinition> scenarios,
                                                   std::string_view id) noexcept;
[[nodiscard]] std::string format_ttk(float ttk_ms);

bool combo_arena_option(const char* label, std::string& value);
bool combo_weapon_option(const char* label, std::string& value);

template <typename Enum, std::size_t N>
bool combo_enum_option(const char* label, Enum& value, const std::array<Enum, N>& values,
                       std::string_view (*label_fn)(Enum) noexcept) {
    const std::string preview(label_fn(value));
    bool changed = false;
    if (ImGui::BeginCombo(label, preview.c_str())) {
        for (Enum candidate : values) {
            const bool sel = (value == candidate);
            const std::string item_lbl(label_fn(candidate));
            if (ImGui::Selectable(item_lbl.c_str(), sel)) {
                value = candidate;
                changed = true;
            }
            if (sel) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

void apply_modern_theme(float scale);

void draw_sparkline(ImDrawList* draw_list, const ImVec2& origin, const ImVec2& size,
                    std::span<const float> values, ImU32 line_color, ImU32 fill_bg, float scale,
                    std::vector<float>& normalized_scratch);

void draw_crosshair_and_hitmarker(ImDrawList* draw_list, const math::vec2& center,
                                  const CrosshairConfig& cfg, float hitmarker_alpha,
                                  bool hitmarker_kill, bool on_target);

} // namespace aim::ui
