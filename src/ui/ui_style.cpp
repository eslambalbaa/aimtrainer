#include "ui_style.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace aim::ui {
namespace {

void normalize_sparkline_into(std::span<const float> values, std::vector<float>& out) {
    out.clear();
    if (values.empty()) {
        return;
    }
    bool have_finite = false;
    float min_v = 0.0f;
    float max_v = 0.0f;
    for (float v : values) {
        if (!std::isfinite(v)) {
            continue;
        }
        if (!have_finite) {
            min_v = v;
            max_v = v;
            have_finite = true;
        } else {
            min_v = std::min(min_v, v);
            max_v = std::max(max_v, v);
        }
    }
    if (!have_finite) {
        out.assign(values.size(), 0.5f);
        return;
    }
    const float range = max_v - min_v;
    if (range <= math::kEpsilon) {
        out.assign(values.size(), 0.5f);
        return;
    }
    out.reserve(values.size());
    for (float v : values) {
        const float safe_v = std::isfinite(v) ? v : min_v;
        out.push_back(math::saturate((safe_v - min_v) / range));
    }
}

} // namespace

void UiViewContext::invalidate_stats_caches() {
    aggregate_cache.clear();
    post_run_cache_valid = false;
    post_run_recent_scores.clear();
    history_scenario_cache_valid = false;
    history_recent_cache_valid = false;
    cached_stats_store = nullptr;
    cached_stats_revision = 0;
    stats_cache_valid = false;
}

void UiViewContext::sync_stats_cache(const IStatsStore* store) {
    if (store == nullptr) {
        if (stats_cache_valid || cached_stats_store != nullptr) {
            invalidate_stats_caches();
        }
        return;
    }
    const std::uint64_t rev = store->revision();
    if (!stats_cache_valid || store != cached_stats_store || rev != cached_stats_revision) {
        invalidate_stats_caches();
        cached_stats_store = store;
        cached_stats_revision = rev;
        stats_cache_valid = true;
    }
}

const ScenarioAggregateStats& UiViewContext::cached_aggregate(const IStatsStore* store,
                                                              const std::string& scenario_id) {
    sync_stats_cache(store);
    auto it = aggregate_cache.find(scenario_id);
    if (it == aggregate_cache.end()) {
        it = aggregate_cache.emplace(scenario_id, store->aggregate_for_scenario(scenario_id)).first;
    }
    return it->second;
}

void UiViewContext::push_frame_time(float frame_time_ms) noexcept {
    if (frame_time_ms <= 0.0f || !std::isfinite(frame_time_ms)) {
        return;
    }
    frame_history_samples[frame_history_write] = frame_time_ms;
    frame_history_write = (frame_history_write + 1u) % FrameTimeHistory::kCapacity;
    if (frame_history_count < FrameTimeHistory::kCapacity) {
        ++frame_history_count;
    }
}

void UiViewContext::fill_ordered_frame_samples(std::vector<float>& out) const {
    out.clear();
    out.reserve(frame_history_count);
    if (frame_history_count < FrameTimeHistory::kCapacity) {
        for (std::size_t i = 0; i < frame_history_count; ++i) {
            out.push_back(frame_history_samples[i]);
        }
    } else {
        for (std::size_t i = 0; i < FrameTimeHistory::kCapacity; ++i) {
            out.push_back(
                frame_history_samples[(frame_history_write + i) % FrameTimeHistory::kCapacity]);
        }
    }
}

ImU32 to_im_col32(const math::vec4& c, float alpha_scale) noexcept {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(math::saturate(c.x), math::saturate(c.y),
                                                 math::saturate(c.z),
                                                 math::saturate(c.w * alpha_scale)));
}

ImU32 to_u32(const ImVec4& c, float alpha_override) noexcept {
    ImVec4 v = c;
    if (alpha_override >= 0.0f) {
        v.w = alpha_override;
    }
    return ImGui::ColorConvertFloat4ToU32(v);
}

ImVec4 with_alpha(const ImVec4& c, float alpha) noexcept {
    return ImVec4(c.x, c.y, c.z, alpha);
}

void push_accent_button(const ImVec4& accent) {
    ImGui::PushStyleColor(ImGuiCol_Button, with_alpha(accent, 0.24f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, with_alpha(accent, 0.42f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, with_alpha(accent, 0.58f));
    ImGui::PushStyleColor(ImGuiCol_Border, with_alpha(accent, 0.58f));
}

void pop_accent_button() {
    ImGui::PopStyleColor(4);
}

void push_danger_button() {
    ImGui::PushStyleColor(ImGuiCol_Button, with_alpha(kPalette.danger, 0.22f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, with_alpha(kPalette.danger, 0.40f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, with_alpha(kPalette.danger, 0.58f));
    ImGui::PushStyleColor(ImGuiCol_Border, with_alpha(kPalette.danger, 0.52f));
}

void pop_danger_button() {
    ImGui::PopStyleColor(4);
}

ImVec4 mode_accent_color(ScenarioMode mode) noexcept {
    switch (mode) {
    case ScenarioMode::Clicking:
        return kPalette.cyan;
    case ScenarioMode::Tracking:
        return kPalette.mint;
    case ScenarioMode::Switching:
        return kPalette.coral;
    }
    return kPalette.cyan;
}

ImU32 mode_accent_u32(ScenarioMode mode, float alpha) noexcept {
    return to_u32(mode_accent_color(mode), alpha);
}

void emit_nav(std::vector<UiAction>& out, UiScreen target) {
    UiAction action;
    action.type = UiAction::Type::NavigateScreen;
    action.target_screen = target;
    out.push_back(std::move(action));
}

void emit_simple(std::vector<UiAction>& out, UiAction::Type type, std::string id) {
    UiAction action;
    action.type = type;
    action.target_id = std::move(id);
    out.push_back(std::move(action));
}

std::string_view scenario_name_or_id(std::span<const ScenarioDefinition> scenarios,
                                     std::string_view id) noexcept {
    for (const ScenarioDefinition& sc : scenarios) {
        if (sc.id == id) {
            return sc.name;
        }
    }
    return id;
}

std::string format_ttk(float ttk_ms) {
    if (!std::isfinite(ttk_ms) || ttk_ms <= 0.5f) {
        return "-";
    }
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.0f ms", static_cast<double>(ttk_ms));
    return std::string(buf);
}

bool combo_arena_option(const char* label, std::string& value) {
    const char* preview = kAutoArenaDisplayName;
    if (value != kAutoArenaId) {
        if (const ArenaSpecInfo* spec = find_arena_spec(value); spec != nullptr) {
            preview = spec->display_name;
        }
    }
    bool changed = false;
    if (ImGui::BeginCombo(label, preview)) {
        const bool auto_sel = (value == kAutoArenaId);
        if (ImGui::Selectable(kAutoArenaDisplayName, auto_sel)) {
            value = kAutoArenaId;
            changed = true;
        }
        if (auto_sel) {
            ImGui::SetItemDefaultFocus();
        }
        for (const ArenaSpecInfo& spec : kArenaCatalog) {
            const bool sel = (value == spec.id);
            if (ImGui::Selectable(spec.display_name, sel)) {
                value = spec.id;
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

bool combo_weapon_option(const char* label, std::string& value) {
    const WeaponSpecInfo& current = weapon_spec_or_default(value);
    bool changed = false;
    if (ImGui::BeginCombo(label, current.display_name)) {
        for (const WeaponSpecInfo& spec : kWeaponCatalog) {
            const bool sel = (value == spec.id);
            if (ImGui::Selectable(spec.display_name, sel)) {
                value = spec.id;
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

void apply_modern_theme(float scale) {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 12.0f;
    style.ChildRounding = 10.0f;
    style.FrameRounding = 7.0f;
    style.PopupRounding = 10.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 7.0f;
    style.TabRounding = 7.0f;
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.WindowPadding = ImVec2(20.0f, 18.0f);
    style.FramePadding = ImVec2(14.0f, 8.0f);
    style.ItemSpacing = ImVec2(12.0f, 10.0f);
    style.ScrollbarSize = 9.0f;

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_Text] = kPalette.text_primary;
    colors[ImGuiCol_TextDisabled] = kPalette.text_muted;
    colors[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.072f, 0.102f, 0.94f);
    colors[ImGuiCol_ChildBg] = ImVec4(0.082f, 0.106f, 0.148f, 0.94f);
    colors[ImGuiCol_PopupBg] = ImVec4(0.070f, 0.092f, 0.132f, 0.97f);
    colors[ImGuiCol_Border] = kPalette.border;
    colors[ImGuiCol_BorderShadow] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.11f, 0.14f, 0.20f, 1.00f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.15f, 0.20f, 0.28f, 1.00f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.18f, 0.25f, 0.35f, 1.00f);
    colors[ImGuiCol_TitleBg] = ImVec4(0.055f, 0.072f, 0.102f, 1.00f);
    colors[ImGuiCol_TitleBgActive] = ImVec4(0.075f, 0.098f, 0.140f, 1.00f);
    colors[ImGuiCol_Button] = ImVec4(0.12f, 0.16f, 0.23f, 1.00f);
    colors[ImGuiCol_ButtonHovered] = with_alpha(kPalette.cyan, 0.32f);
    colors[ImGuiCol_ButtonActive] = with_alpha(kPalette.cyan, 0.52f);
    colors[ImGuiCol_Header] = with_alpha(kPalette.cyan, 0.22f);
    colors[ImGuiCol_HeaderHovered] = with_alpha(kPalette.cyan, 0.36f);
    colors[ImGuiCol_HeaderActive] = with_alpha(kPalette.cyan, 0.52f);
    colors[ImGuiCol_SliderGrab] = with_alpha(kPalette.cyan, 0.95f);
    colors[ImGuiCol_SliderGrabActive] = kPalette.mint;
    colors[ImGuiCol_CheckMark] = kPalette.mint;
    colors[ImGuiCol_Tab] = ImVec4(0.09f, 0.12f, 0.17f, 1.00f);
    colors[ImGuiCol_TabHovered] = with_alpha(kPalette.cyan, 0.35f);
    colors[ImGuiCol_TabSelected] = with_alpha(kPalette.cyan, 0.28f);
    colors[ImGuiCol_PlotLines] = kPalette.cyan;
    colors[ImGuiCol_PlotHistogram] = kPalette.mint;
    colors[ImGuiCol_Separator] = with_alpha(kPalette.border, 0.75f);
    colors[ImGuiCol_TableHeaderBg] = ImVec4(0.10f, 0.13f, 0.19f, 1.00f);
    colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.08f, 0.10f, 0.15f, 0.55f);

    if (scale > 0.5f && std::fabs(scale - 1.0f) > 0.05f) {
        style.ScaleAllSizes(scale);
    }
}

void draw_sparkline(ImDrawList* draw_list, const ImVec2& origin, const ImVec2& size,
                    std::span<const float> values, ImU32 line_color, ImU32 fill_bg, float scale,
                    std::vector<float>& normalized_scratch) {
    const float rounding = 8.0f * scale;
    draw_list->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), fill_bg,
                             rounding);
    draw_list->AddRect(origin, ImVec2(origin.x + size.x, origin.y + size.y),
                       to_u32(kPalette.border, 0.85f), rounding);

    // Subtle horizontal guide lines.
    const float guide_inset = 6.0f * scale;
    for (int g = 1; g <= 3; ++g) {
        const float gy = origin.y + size.y * (static_cast<float>(g) * 0.25f);
        draw_list->AddLine(ImVec2(origin.x + guide_inset, gy),
                           ImVec2(origin.x + size.x - guide_inset, gy),
                           to_u32(kPalette.border, 0.35f), 1.0f);
    }

    normalize_sparkline_into(values, normalized_scratch);
    if (normalized_scratch.empty()) {
        return;
    }

    const float pad = 8.0f * scale;
    const float w = std::max(1.0f, size.x - 2.0f * pad);
    const float h = std::max(1.0f, size.y - 2.0f * pad);
    const float bottom_y = origin.y + size.y - pad;
    const std::size_t n = normalized_scratch.size();

    if (n == 1) {
        const ImVec2 pt(origin.x + pad + w * 0.5f,
                        origin.y + pad + h * (1.0f - normalized_scratch[0]));
        draw_list->AddCircleFilled(pt, 4.0f * scale, line_color);
        return;
    }

    const ImU32 area_fill = (line_color & 0x00FFFFFFu) | (0x2Au << 24u);
    for (std::size_t i = 1; i < n; ++i) {
        const float x0 =
            origin.x + pad + (static_cast<float>(i - 1) / static_cast<float>(n - 1)) * w;
        const float y0 = origin.y + pad + (1.0f - normalized_scratch[i - 1]) * h;
        const float x1 = origin.x + pad + (static_cast<float>(i) / static_cast<float>(n - 1)) * w;
        const float y1 = origin.y + pad + (1.0f - normalized_scratch[i]) * h;
        draw_list->AddQuadFilled(ImVec2(x0, y0), ImVec2(x1, y1), ImVec2(x1, bottom_y),
                                 ImVec2(x0, bottom_y), area_fill);
        draw_list->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), line_color, 2.2f * scale);
    }

    const ImVec2 last_pt(origin.x + pad + w,
                         origin.y + pad + (1.0f - normalized_scratch.back()) * h);
    draw_list->AddCircleFilled(last_pt, 3.5f * scale, line_color);
}

void draw_crosshair_and_hitmarker(ImDrawList* draw_list, const math::vec2& center,
                                  const CrosshairConfig& cfg, float hitmarker_alpha,
                                  bool hitmarker_kill, bool on_target) {
    math::vec4 active_col = cfg.color;
    if (on_target) {
        // Subtle crisp luminance boost when hovering over an active target.
        active_col.x = math::saturate(active_col.x * 0.75f + 0.25f);
        active_col.y = math::saturate(active_col.y * 0.80f + 0.20f);
        active_col.z = math::saturate(active_col.z * 0.75f + 0.25f);
    }

    const ImU32 main_col = to_im_col32(active_col);
    const ImU32 outline_col = to_im_col32(cfg.outline_color);
    const float thick = std::max(1.0f, cfg.thickness_px);
    const float outline = std::max(0.0f, cfg.outline_px);

    if (cfg.style == CrosshairStyle::Cross || cfg.style == CrosshairStyle::CrossDot) {
        const auto segments = compute_crosshair_segments(center, cfg);
        for (const auto& seg : segments) {
            if (outline > 0.0f) {
                const math::vec2 dir = math::normalize(seg.b - seg.a);
                const math::vec2 ext_a = seg.a - dir * outline;
                const math::vec2 ext_b = seg.b + dir * outline;
                draw_list->AddLine(ImVec2(ext_a.x, ext_a.y), ImVec2(ext_b.x, ext_b.y), outline_col,
                                   thick + 2.0f * outline);
            }
            draw_list->AddLine(ImVec2(seg.a.x, seg.a.y), ImVec2(seg.b.x, seg.b.y), main_col, thick);
        }
    }

    if (cfg.style == CrosshairStyle::Dot || cfg.style == CrosshairStyle::CrossDot) {
        const float r = std::max(1.5f, thick * 0.75f);
        if (outline > 0.0f) {
            draw_list->AddCircleFilled(ImVec2(center.x, center.y), r + outline, outline_col, 16);
        }
        draw_list->AddCircleFilled(ImVec2(center.x, center.y), r, main_col, 16);
    }

    if (cfg.style == CrosshairStyle::Circle) {
        const float r = std::max(3.0f, cfg.size_px + cfg.gap_px);
        if (outline > 0.0f) {
            draw_list->AddCircle(ImVec2(center.x, center.y), r, outline_col, 32,
                                 thick + 2.0f * outline);
        }
        draw_list->AddCircle(ImVec2(center.x, center.y), r, main_col, 32, thick);
    }

    if (cfg.hitmarker_enabled && hitmarker_alpha > 0.01f) {
        const math::vec4& hm_vec = hitmarker_kill ? cfg.kill_hitmarker_color : cfg.hitmarker_color;
        const ImU32 hm_col = to_im_col32(hm_vec, hitmarker_alpha);
        const ImU32 hm_outline = IM_COL32(0, 0, 0, static_cast<int>(190.0f * hitmarker_alpha));
        const float boost = hitmarker_kill ? 4.0f : 0.0f;
        const float hm_thick = hitmarker_kill ? 2.6f : 2.0f;
        const auto hm_segs = compute_hitmarker_segments(center, 5.0f, 12.5f + boost);
        for (const auto& seg : hm_segs) {
            draw_list->AddLine(ImVec2(seg.a.x, seg.a.y), ImVec2(seg.b.x, seg.b.y), hm_outline,
                               hm_thick + 2.0f);
            draw_list->AddLine(ImVec2(seg.a.x, seg.a.y), ImVec2(seg.b.x, seg.b.y), hm_col,
                               hm_thick);
        }
    }
}

} // namespace aim::ui
