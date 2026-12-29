#include "ui_settings_view.hpp"

#include "ui_shell.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>

namespace aim::ui {

void render_settings(UiViewContext& ctx, const UiFrameState& state, std::vector<UiAction>& out) {
    // Keep draft synchronized with live config so hotkey/pause changes stay consistent.
    if (state.config != nullptr) {
        ctx.draft_config = *state.config;
    } else if (!ctx.draft_config.has_value()) {
        ctx.draft_config = AppConfig{};
    }
    AppConfig& cfg = *ctx.draft_config;

    if (!begin_app_shell(ctx, UiScreen::Settings, state, out)) {
        return;
    }

    ctx.push_font_safe(ctx.font_title);
    ImGui::TextUnformatted("Settings");
    ctx.pop_font_safe(ctx.font_title);
    ImGui::Spacing();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float max_ctrl_w = std::max(ctx.s(180.0f), ImGui::GetContentRegionAvail().x * 0.55f);
    const auto ctrl_w = [&](float base_px) {
        return std::min(ctx.s(base_px), max_ctrl_w);
    };

    bool changed = false;
    if (ImGui::BeginTabBar("##SettingsTabs")) {
        if (ImGui::BeginTabItem("Aim & Sensitivity")) {
            ImGui::Spacing();
            ImGui::SetNextItemWidth(ctrl_w(360.0f));
            changed |= ImGui::SliderFloat("cm / 360", &cfg.aim.cm_per_360, 1.0f, 300.0f, "%.2f cm");
            ImGui::SetNextItemWidth(ctrl_w(220.0f));
            if (ImGui::InputFloat("Mouse DPI", &cfg.aim.mouse_dpi, 50.0f, 200.0f, "%.0f")) {
                cfg.aim.mouse_dpi = math::clamp(cfg.aim.mouse_dpi, 50.0f, 64000.0f);
                changed = true;
            }

            const float deg_per_cnt =
                degrees_per_mouse_count(cfg.aim.cm_per_360, cfg.aim.mouse_dpi);
            ctx.push_font_safe(ctx.font_mono);
            ImGui::TextDisabled("%.5f deg/count   |   %.2f in/360",
                                static_cast<double>(deg_per_cnt),
                                static_cast<double>(cfg.aim.cm_per_360 / kCmPerInch));
            ctx.pop_font_safe(ctx.font_mono);

            ImGui::Spacing();
            ImGui::SetNextItemWidth(ctrl_w(360.0f));
            changed |= ImGui::SliderFloat("FOV", &cfg.aim.fov_degrees, 20.0f, 160.0f, "%.1f");
            constexpr std::array<FovMode, 3> kFovModes{
                FovMode::Horizontal16x9,
                FovMode::Vertical,
                FovMode::HorizontalActual,
            };
            ImGui::SetNextItemWidth(ctrl_w(260.0f));
            changed |= combo_enum_option("FOV Mode", cfg.aim.fov_mode, kFovModes, fov_mode_label);
            const float aspect = vp->Size.y > 1.0f ? (vp->Size.x / vp->Size.y) : (16.0f / 9.0f);
            const float vfov_rad =
                compute_vertical_fov_rad(cfg.aim.fov_degrees, cfg.aim.fov_mode, aspect);
            ctx.push_font_safe(ctx.font_mono);
            ImGui::TextDisabled("Effective VFOV: %.2f deg   |   HFOV: %.2f deg",
                                static_cast<double>(math::degrees(vfov_rad)),
                                static_cast<double>(compute_horizontal_fov_deg(vfov_rad, aspect)));
            ctx.pop_font_safe(ctx.font_mono);

            ImGui::Spacing();
            changed |= ImGui::Checkbox("Invert Y Axis", &cfg.aim.invert_y);
            changed |=
                ImGui::Checkbox("Raw Mouse Input (Zero Acceleration)", &cfg.aim.raw_mouse_input);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Crosshair")) {
            ImGui::Spacing();
            int style_int = static_cast<int>(cfg.crosshair.style);
            const char* styles[] = {"Cross", "Dot", "Circle", "Cross + Dot"};
            ImGui::SetNextItemWidth(ctrl_w(260.0f));
            if (ImGui::Combo("Style", &style_int, styles, 4)) {
                cfg.crosshair.style = static_cast<CrosshairStyle>(style_int);
                changed = true;
            }
            ImGui::SetNextItemWidth(ctrl_w(320.0f));
            changed |= ImGui::SliderFloat("Size (px)", &cfg.crosshair.size_px, 1.0f, 64.0f);
            ImGui::SetNextItemWidth(ctrl_w(320.0f));
            changed |=
                ImGui::SliderFloat("Thickness (px)", &cfg.crosshair.thickness_px, 1.0f, 16.0f);
            ImGui::SetNextItemWidth(ctrl_w(320.0f));
            changed |= ImGui::SliderFloat("Gap (px)", &cfg.crosshair.gap_px, 0.0f, 64.0f);
            ImGui::SetNextItemWidth(ctrl_w(320.0f));
            changed |= ImGui::SliderFloat("Outline (px)", &cfg.crosshair.outline_px, 0.0f, 8.0f);
            ImGui::SetNextItemWidth(ctrl_w(320.0f));
            changed |= ImGui::ColorEdit4("Color", &cfg.crosshair.color.x);
            ImGui::SetNextItemWidth(ctrl_w(320.0f));
            changed |= ImGui::ColorEdit4("Outline Color", &cfg.crosshair.outline_color.x);
            changed |= ImGui::Checkbox("Hitmarkers", &cfg.crosshair.hitmarker_enabled);
            if (cfg.crosshair.hitmarker_enabled) {
                ImGui::SetNextItemWidth(ctrl_w(320.0f));
                changed |= ImGui::ColorEdit4("Hitmarker Color", &cfg.crosshair.hitmarker_color.x);
                ImGui::SetNextItemWidth(ctrl_w(320.0f));
                changed |= ImGui::ColorEdit4("Kill Hitmarker Color",
                                             &cfg.crosshair.kill_hitmarker_color.x);
            }

            ImGui::Spacing();
            ImGui::TextDisabled("Live Preview");
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 box_sz(ctx.s(220.0f), ctx.s(132.0f));
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p, ImVec2(p.x + box_sz.x, p.y + box_sz.y), to_u32(kPalette.chart_bg),
                              ctx.s(10.0f));
            dl->AddRect(p, ImVec2(p.x + box_sz.x, p.y + box_sz.y), to_u32(kPalette.border),
                        ctx.s(10.0f));
            draw_crosshair_and_hitmarker(dl, {p.x + box_sz.x * 0.5f, p.y + box_sz.y * 0.5f},
                                         cfg.crosshair, 0.0f, false, false);
            ImGui::Dummy(box_sz);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Video")) {
            ImGui::Spacing();
            constexpr std::array<WindowMode, 3> kWindowModes{
                WindowMode::Windowed,
                WindowMode::BorderlessFullscreen,
                WindowMode::ExclusiveFullscreen,
            };
            ImGui::SetNextItemWidth(ctrl_w(280.0f));
            if (combo_enum_option("Display Mode (F11)", cfg.video.window_mode, kWindowModes,
                                  window_mode_label)) {
                cfg.video.borderless_fullscreen =
                    (cfg.video.window_mode == WindowMode::BorderlessFullscreen);
                changed = true;
            }

            const bool is_borderless = (cfg.video.window_mode == WindowMode::BorderlessFullscreen);
            const bool is_exclusive = (cfg.video.window_mode == WindowMode::ExclusiveFullscreen);
            const Extent2D native_ext = state.native_display_extent.valid()
                                            ? state.native_display_extent
                                            : state.current_framebuffer_extent;

            char res_preview[64]{};
            if (is_borderless) {
                std::snprintf(res_preview, sizeof(res_preview), "Native (%u x %u)",
                              native_ext.width, native_ext.height);
            } else if (cfg.video.width == 0u || cfg.video.height == 0u) {
                if (is_exclusive && native_ext.valid()) {
                    std::snprintf(res_preview, sizeof(res_preview), "Auto (Native %u x %u)",
                                  native_ext.width, native_ext.height);
                } else {
                    std::snprintf(res_preview, sizeof(res_preview), "Auto (Fit Screen)");
                }
            } else {
                const bool matches_native =
                    (cfg.video.width == native_ext.width && cfg.video.height == native_ext.height);
                if (matches_native) {
                    std::snprintf(res_preview, sizeof(res_preview), "%u x %u (Native)",
                                  cfg.video.width, cfg.video.height);
                } else {
                    std::snprintf(res_preview, sizeof(res_preview), "%u x %u", cfg.video.width,
                                  cfg.video.height);
                }
            }

            ImGui::BeginDisabled(is_borderless);
            ImGui::SetNextItemWidth(ctrl_w(280.0f));
            if (ImGui::BeginCombo("Resolution", res_preview)) {
                const bool auto_sel = (cfg.video.width == 0u || cfg.video.height == 0u);
                char auto_lbl[64]{};
                if (is_exclusive && native_ext.valid()) {
                    std::snprintf(auto_lbl, sizeof(auto_lbl), "Auto (Native %u x %u)",
                                  native_ext.width, native_ext.height);
                } else {
                    std::snprintf(auto_lbl, sizeof(auto_lbl), "Auto (Fit Screen)");
                }
                if (ImGui::Selectable(auto_lbl, auto_sel)) {
                    cfg.video.width = 0u;
                    cfg.video.height = 0u;
                    changed = true;
                }
                if (auto_sel) {
                    ImGui::SetItemDefaultFocus();
                }

                for (const DisplayResolution& r : state.available_resolutions) {
                    char item_lbl[64]{};
                    if (is_exclusive && r.refresh_hz > 1.0f) {
                        if (r.native) {
                            std::snprintf(item_lbl, sizeof(item_lbl), "%u x %u @ %.0f Hz (Native)",
                                          r.width, r.height, static_cast<double>(r.refresh_hz));
                        } else {
                            std::snprintf(item_lbl, sizeof(item_lbl), "%u x %u @ %.0f Hz", r.width,
                                          r.height, static_cast<double>(r.refresh_hz));
                        }
                    } else if (r.native) {
                        std::snprintf(item_lbl, sizeof(item_lbl), "%u x %u (Native)", r.width,
                                      r.height);
                    } else {
                        std::snprintf(item_lbl, sizeof(item_lbl), "%u x %u", r.width, r.height);
                    }
                    const bool sel = (cfg.video.width == r.width && cfg.video.height == r.height);
                    if (ImGui::Selectable(item_lbl, sel)) {
                        cfg.video.width = r.width;
                        cfg.video.height = r.height;
                        changed = true;
                    }
                    if (sel) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();

            ctx.push_font_safe(ctx.font_mono);
            if (state.current_framebuffer_extent.valid()) {
                ImGui::TextDisabled("Active Output: %u x %u  |  UI Scale: %.0f%%",
                                    state.current_framebuffer_extent.width,
                                    state.current_framebuffer_extent.height,
                                    static_cast<double>(ctx.ui_scale * 100.0f));
            }
            ctx.pop_font_safe(ctx.font_mono);
            if (is_borderless) {
                ImGui::TextDisabled(
                    "Windowed Fullscreen automatically matches your display's native "
                    "resolution.");
            }
            ImGui::Spacing();

            constexpr std::array<PresentMode, 3> kPresentModes{
                PresentMode::Immediate,
                PresentMode::Mailbox,
                PresentMode::Fifo,
            };
            ImGui::SetNextItemWidth(ctrl_w(280.0f));
            changed |= combo_enum_option("Present Mode", cfg.video.present_mode, kPresentModes,
                                         present_mode_label);
            int max_fps = static_cast<int>(cfg.video.max_fps);
            ImGui::SetNextItemWidth(ctrl_w(220.0f));
            if (ImGui::InputInt("Max FPS (0 = Uncapped)", &max_fps, 30, 120)) {
                if (max_fps <= 0) {
                    cfg.video.max_fps = 0u;
                } else {
                    cfg.video.max_fps = static_cast<std::uint32_t>(std::clamp(max_fps, 30, 2000));
                }
                changed = true;
            }
            int msaa_idx = 2;
            if (cfg.video.msaa_samples == 1u) {
                msaa_idx = 0;
            } else if (cfg.video.msaa_samples == 2u) {
                msaa_idx = 1;
            } else if (cfg.video.msaa_samples == 8u) {
                msaa_idx = 3;
            }
            const char* msaa_opts[] = {"1x (Off)", "2x MSAA", "4x MSAA", "8x MSAA"};
            constexpr std::array<std::uint32_t, 4> kMsaaValues{1u, 2u, 4u, 8u};
            ImGui::SetNextItemWidth(ctrl_w(220.0f));
            if (ImGui::Combo("MSAA (Restart Required)", &msaa_idx, msaa_opts, 4)) {
                cfg.video.msaa_samples = kMsaaValues[static_cast<std::size_t>(msaa_idx)];
                changed = true;
            }
            changed |= ImGui::Checkbox("Show FPS Overlay", &cfg.video.show_fps_overlay);
            changed |= ImGui::Checkbox("Show Frametime Graph", &cfg.video.show_frametime_graph);

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextDisabled("Arena & Weapon Viewmodel");
            ImGui::SetNextItemWidth(ctrl_w(280.0f));
            changed |= combo_arena_option("Arena Map", cfg.video.selected_arena);
            changed |= ImGui::Checkbox("Show Weapon Viewmodel (V)", &cfg.video.viewmodel_enabled);
            ImGui::BeginDisabled(!cfg.video.viewmodel_enabled);
            ImGui::SetNextItemWidth(ctrl_w(280.0f));
            changed |= combo_weapon_option("Weapon Model", cfg.video.viewmodel_weapon);
            ImGui::SetNextItemWidth(ctrl_w(320.0f));
            changed |= ImGui::SliderFloat("Viewmodel FOV", &cfg.video.viewmodel_fov_deg, 45.0f,
                                          90.0f, "%.0f deg");
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Audio")) {
            ImGui::Spacing();
            changed |= ImGui::Checkbox("Mute All Audio", &cfg.audio.muted);
            ImGui::SetNextItemWidth(ctrl_w(340.0f));
            changed |= ImGui::SliderFloat("Master Volume", &cfg.audio.master_volume, 0.0f, 2.0f);
            ImGui::SetNextItemWidth(ctrl_w(340.0f));
            changed |= ImGui::SliderFloat("Hit Volume", &cfg.audio.hit_volume, 0.0f, 2.0f);
            ImGui::SetNextItemWidth(ctrl_w(340.0f));
            changed |= ImGui::SliderFloat("Kill Volume", &cfg.audio.kill_volume, 0.0f, 2.0f);
            ImGui::SetNextItemWidth(ctrl_w(340.0f));
            changed |= ImGui::SliderFloat("Miss Volume", &cfg.audio.miss_volume, 0.0f, 2.0f);
            ImGui::SetNextItemWidth(ctrl_w(340.0f));
            changed |= ImGui::SliderFloat("UI Volume", &cfg.audio.ui_volume, 0.0f, 2.0f);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    push_accent_button(kPalette.cyan);
    const bool explicit_save = ImGui::Button("Save Settings", ImVec2(ctx.s(190.0f), ctx.s(40.0f)));
    pop_accent_button();
    if (explicit_save || changed) {
        UiAction act;
        act.type = UiAction::Type::UpdateConfig;
        act.updated_config = cfg;
        act.force_save_config = explicit_save;
        out.push_back(std::move(act));
    }

    end_app_shell();
}

} // namespace aim::ui
