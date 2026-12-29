#include "core/i_ui.hpp"

#include "ui_helpers.hpp"
#include "vk_descriptor_pool_raii.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <volk.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace aim {
namespace {

struct ImGuiContextDeleter {
    void operator()(ImGuiContext* ctx) const noexcept {
        if (ctx != nullptr) {
            ImGui::DestroyContext(ctx);
        }
    }
};

using ScopedImGuiContext = std::unique_ptr<ImGuiContext, ImGuiContextDeleter>;

VkSampleCountFlagBits to_vk_sample_count(std::uint32_t samples) noexcept {
    switch (samples) {
    case 8:
        return VK_SAMPLE_COUNT_8_BIT;
    case 4:
        return VK_SAMPLE_COUNT_4_BIT;
    case 2:
        return VK_SAMPLE_COUNT_2_BIT;
    default:
        return VK_SAMPLE_COUNT_1_BIT;
    }
}

ImU32 to_im_col32(const math::vec4& c, float alpha_scale = 1.0f) noexcept {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(math::saturate(c.x), math::saturate(c.y),
                                                 math::saturate(c.z),
                                                 math::saturate(c.w * alpha_scale)));
}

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

ImU32 to_u32(const ImVec4& c, float alpha_override = -1.0f) noexcept {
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

ImU32 mode_accent_u32(ScenarioMode mode, float alpha = 1.0f) noexcept {
    return to_u32(mode_accent_color(mode), alpha);
}

struct NamedOption {
    const char* id;
    const char* label;
};

constexpr std::array<NamedOption, 7> kArenaOptions{{
    {"auto", "Scenario Default"},
    {"shooting_range", "Tactical Shooting Range"},
    {"desert_courtyard", "Desert Courtyard"},
    {"sky_colosseum", "Sky Colosseum (Open Air)"},
    {"warehouse", "Industrial Warehouse"},
    {"cyber_lab", "Cyber Esports Lab"},
    {"minimal", "Minimal Pro Grid"},
}};

constexpr std::array<NamedOption, 3> kWeaponOptions{{
    {"rifle", "HK 416 Tactical Rifle"},
    {"pistol", "TTI Combat Master Pistol"},
    {"minimal", "Minimal Trainer"},
}};

template <std::size_t N>
int find_option_index(const std::array<NamedOption, N>& opts, std::string_view id) noexcept {
    for (std::size_t i = 0; i < N; ++i) {
        if (id == opts[i].id) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

template <std::size_t N>
bool combo_named_option(const char* label, const std::array<NamedOption, N>& opts,
                        std::string& value) {
    int idx = find_option_index(opts, value);
    bool changed = false;
    if (ImGui::BeginCombo(label, opts[static_cast<std::size_t>(idx)].label)) {
        for (std::size_t i = 0; i < N; ++i) {
            const bool sel = (static_cast<int>(i) == idx);
            if (ImGui::Selectable(opts[i].label, sel)) {
                value = opts[i].id;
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
                    std::span<const float> values, ImU32 line_color, ImU32 fill_bg, float scale) {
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

    const ui::SparklineSeries series = ui::normalize_sparkline(values);
    if (series.normalized_y.empty()) {
        return;
    }

    const float pad = 8.0f * scale;
    const float w = std::max(1.0f, size.x - 2.0f * pad);
    const float h = std::max(1.0f, size.y - 2.0f * pad);
    const float bottom_y = origin.y + size.y - pad;
    const std::size_t n = series.normalized_y.size();

    if (n == 1) {
        const ImVec2 pt(origin.x + pad + w * 0.5f,
                        origin.y + pad + h * (1.0f - series.normalized_y[0]));
        draw_list->AddCircleFilled(pt, 4.0f * scale, line_color);
        return;
    }

    const ImU32 area_fill = (line_color & 0x00FFFFFFu) | (0x2Au << 24u);
    for (std::size_t i = 1; i < n; ++i) {
        const float x0 =
            origin.x + pad + (static_cast<float>(i - 1) / static_cast<float>(n - 1)) * w;
        const float y0 = origin.y + pad + (1.0f - series.normalized_y[i - 1]) * h;
        const float x1 = origin.x + pad + (static_cast<float>(i) / static_cast<float>(n - 1)) * w;
        const float y1 = origin.y + pad + (1.0f - series.normalized_y[i]) * h;
        draw_list->AddQuadFilled(ImVec2(x0, y0), ImVec2(x1, y1), ImVec2(x1, bottom_y),
                                 ImVec2(x0, bottom_y), area_fill);
        draw_list->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), line_color, 2.2f * scale);
    }

    const ImVec2 last_pt(origin.x + pad + w,
                         origin.y + pad + (1.0f - series.normalized_y.back()) * h);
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
        const auto segments = ui::compute_crosshair_segments(center, cfg);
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
        const auto hm_segs = ui::compute_hitmarker_segments(center, 5.0f, 12.5f + boost);
        for (const auto& seg : hm_segs) {
            draw_list->AddLine(ImVec2(seg.a.x, seg.a.y), ImVec2(seg.b.x, seg.b.y), hm_outline,
                               hm_thick + 2.0f);
            draw_list->AddLine(ImVec2(seg.a.x, seg.a.y), ImVec2(seg.b.x, seg.b.y), hm_col,
                               hm_thick);
        }
    }
}

class ImGuiUi final : public IUi {
public:
    ImGuiUi() = default;
    ImGuiUi(const ImGuiUi&) = delete;
    ImGuiUi& operator=(const ImGuiUi&) = delete;
    ImGuiUi(ImGuiUi&&) = delete;
    ImGuiUi& operator=(ImGuiUi&&) = delete;
    ~ImGuiUi() override { shutdown(); }

    Status initialize(IPlatform& platform, IRenderer& renderer,
                      const std::filesystem::path& assets_dir) override {
        if (initialized_) {
            return Status::ok_status();
        }

        auto* window = static_cast<SDL_Window*>(platform.native_window_handle());
        if (window == nullptr) {
            return Status::error(ErrorCode::PlatformError,
                                 "IPlatform returned a null native window handle");
        }

        const UiVulkanContext ctx = renderer.ui_vulkan_context();
        if (ctx.instance == nullptr || ctx.physical_device == nullptr || ctx.device == nullptr ||
            ctx.graphics_queue == nullptr) {
            return Status::error(ErrorCode::GraphicsError,
                                 "IRenderer returned incomplete UiVulkanContext handles");
        }

        auto vk_device = static_cast<VkDevice>(ctx.device);

        const std::array<VkDescriptorPoolSize, 1> pool_sizes{{
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64},
        }};
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_info.maxSets = 64;
        pool_info.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
        pool_info.pPoolSizes = pool_sizes.data();

        VkDescriptorPool raw_pool = VK_NULL_HANDLE;
        if (vkCreateDescriptorPool(vk_device, &pool_info, nullptr, &raw_pool) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "Failed to create Vulkan descriptor pool for ImGui");
        }
        descriptor_pool_ = ui::ScopedDescriptorPool(vk_device, raw_pool);

        IMGUI_CHECKVERSION();
        context_.reset(ImGui::CreateContext());
        if (!context_) {
            descriptor_pool_.reset();
            return Status::error(ErrorCode::InternalError, "Failed to create ImGui context");
        }
        ImGui::SetCurrentContext(context_.get());

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.IniFilename = nullptr;

        const float scale = std::clamp(platform.display_scale(), 0.75f, 3.0f);
        ui_scale_ = scale;
        load_fonts(assets_dir, scale);
        apply_modern_theme(scale);

        if (!ImGui_ImplSDL3_InitForVulkan(window)) {
            context_.reset();
            descriptor_pool_.reset();
            return Status::error(ErrorCode::PlatformError, "ImGui_ImplSDL3_InitForVulkan failed");
        }
        sdl_backend_ready_ = true;

        color_format_ = static_cast<VkFormat>(ctx.swapchain_vk_format);
        if (color_format_ == VK_FORMAT_UNDEFINED) {
            color_format_ = VK_FORMAT_B8G8R8A8_UNORM;
        }

        ImGui_ImplVulkan_InitInfo init_info{};
        init_info.ApiVersion = VK_API_VERSION_1_3;
        init_info.Instance = static_cast<VkInstance>(ctx.instance);
        init_info.PhysicalDevice = static_cast<VkPhysicalDevice>(ctx.physical_device);
        init_info.Device = vk_device;
        init_info.QueueFamily = ctx.graphics_queue_family;
        init_info.Queue = static_cast<VkQueue>(ctx.graphics_queue);
        init_info.DescriptorPool = descriptor_pool_.handle();
        init_info.MinImageCount = std::max(2u, ctx.min_image_count);
        init_info.ImageCount = std::max(init_info.MinImageCount, ctx.image_count);
        init_info.MSAASamples = to_vk_sample_count(ctx.msaa_samples);
        init_info.UseDynamicRendering = true;
        init_info.PipelineRenderingCreateInfo.sType =
            VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
        init_info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
        init_info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &color_format_;

        if (!ImGui_ImplVulkan_Init(&init_info)) {
            ImGui_ImplSDL3_Shutdown();
            sdl_backend_ready_ = false;
            context_.reset();
            descriptor_pool_.reset();
            return Status::error(ErrorCode::GraphicsError, "ImGui_ImplVulkan_Init failed");
        }
        vulkan_backend_ready_ = true;

        platform_ = &platform;
        renderer_ = &renderer;

        platform_->set_raw_event_hook([this](const void* native_event) -> bool {
            if (!initialized_ || native_event == nullptr) {
                return false;
            }
            ImGui::SetCurrentContext(context_.get());
            (void)ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(native_event));
            // Always observe without suppressing platform input tracking; Application gates
            // gameplay/hotkeys via wants_keyboard_capture() / wants_mouse_capture() and screen.
            return false;
        });

        renderer_->set_ui_record_callback([this](void* vk_cmd_buffer) {
            if (initialized_) {
                record_draw_commands(vk_cmd_buffer);
            }
        });

        initialized_ = true;
        return Status::ok_status();
    }

    void shutdown() override {
        if (!initialized_ && !context_ && !descriptor_pool_.valid()) {
            return;
        }
        if (platform_ != nullptr) {
            platform_->set_raw_event_hook(nullptr);
        }
        if (renderer_ != nullptr) {
            renderer_->set_ui_record_callback(nullptr);
            renderer_->wait_idle();
        }
        if (context_) {
            ImGui::SetCurrentContext(context_.get());
        }
        if (vulkan_backend_ready_) {
            ImGui_ImplVulkan_Shutdown();
            vulkan_backend_ready_ = false;
        }
        if (sdl_backend_ready_) {
            ImGui_ImplSDL3_Shutdown();
            sdl_backend_ready_ = false;
        }
        descriptor_pool_.reset();
        context_.reset();
        font_body_ = nullptr;
        font_heading_ = nullptr;
        font_title_ = nullptr;
        font_mono_ = nullptr;
        font_mono_large_ = nullptr;
        platform_ = nullptr;
        renderer_ = nullptr;
        initialized_ = false;
    }

    void begin_frame() override {
        if (!initialized_) {
            return;
        }
        ImGui::SetCurrentContext(context_.get());
        if (platform_ != nullptr) {
            const float current_scale = std::clamp(platform_->display_scale(), 0.75f, 3.0f);
            if (std::fabs(current_scale - ui_scale_) > 0.05f) {
                ui_scale_ = current_scale;
                apply_modern_theme(ui_scale_);
            }
        }
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
    }

    void build_frame(const UiFrameState& state, std::vector<UiAction>& out_actions) override {
        out_actions.clear();
        if (!initialized_) {
            return;
        }
        ImGui::SetCurrentContext(context_.get());

        if (state.timing != nullptr) {
            frame_history_.push(state.timing->frame_time_ms);
        }

        switch (state.screen) {
        case UiScreen::MainMenu:
            render_main_menu(state, out_actions);
            break;
        case UiScreen::ScenarioBrowser:
            render_scenario_browser(state, out_actions);
            break;
        case UiScreen::PlaylistRunner:
            render_playlist_runner(state, out_actions);
            break;
        case UiScreen::InGameHud:
            render_in_game_hud(state);
            break;
        case UiScreen::PauseOverlay:
            render_in_game_hud(state);
            render_pause_overlay(state, out_actions);
            break;
        case UiScreen::PostRunSummary:
            render_post_run_summary(state, out_actions);
            break;
        case UiScreen::Settings:
            render_settings(state, out_actions);
            break;
        case UiScreen::StatsHistory:
            render_stats_history(state, out_actions);
            break;
        }

        render_toasts(state.toast_messages);
    }

    void end_frame() override {
        if (!initialized_) {
            return;
        }
        ImGui::SetCurrentContext(context_.get());
        ImGui::Render();
    }

    void record_draw_commands(void* vk_command_buffer) override {
        if (!initialized_ || vk_command_buffer == nullptr) {
            return;
        }
        ImGui::SetCurrentContext(context_.get());
        ImDrawData* draw_data = ImGui::GetDrawData();
        if (draw_data != nullptr && draw_data->CmdListsCount > 0) {
            ImGui_ImplVulkan_RenderDrawData(draw_data,
                                            static_cast<VkCommandBuffer>(vk_command_buffer));
        }
    }

    void on_swapchain_recreated(const UiVulkanContext& ctx) override {
        if (!initialized_) {
            return;
        }
        ImGui::SetCurrentContext(context_.get());
        const VkFormat next_fmt = ctx.swapchain_vk_format != 0u
                                      ? static_cast<VkFormat>(ctx.swapchain_vk_format)
                                      : color_format_;
        if (next_fmt != color_format_ && vulkan_backend_ready_ && ctx.instance != nullptr &&
            ctx.physical_device != nullptr && ctx.device != nullptr &&
            ctx.graphics_queue != nullptr) {
            if (renderer_ != nullptr) {
                renderer_->wait_idle();
            }
            ImGui_ImplVulkan_Shutdown();
            vulkan_backend_ready_ = false;
            color_format_ = next_fmt;

            ImGui_ImplVulkan_InitInfo init_info{};
            init_info.ApiVersion = VK_API_VERSION_1_3;
            init_info.Instance = static_cast<VkInstance>(ctx.instance);
            init_info.PhysicalDevice = static_cast<VkPhysicalDevice>(ctx.physical_device);
            init_info.Device = static_cast<VkDevice>(ctx.device);
            init_info.QueueFamily = ctx.graphics_queue_family;
            init_info.Queue = static_cast<VkQueue>(ctx.graphics_queue);
            init_info.DescriptorPool = descriptor_pool_.handle();
            init_info.MinImageCount = std::max(2u, ctx.min_image_count);
            init_info.ImageCount = std::max(init_info.MinImageCount, ctx.image_count);
            init_info.MSAASamples = to_vk_sample_count(ctx.msaa_samples);
            init_info.UseDynamicRendering = true;
            init_info.PipelineRenderingCreateInfo.sType =
                VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
            init_info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
            init_info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &color_format_;
            vulkan_backend_ready_ = ImGui_ImplVulkan_Init(&init_info);
            return;
        }
        ImGui_ImplVulkan_SetMinImageCount(std::max(2u, ctx.min_image_count));
    }

    [[nodiscard]] bool wants_mouse_capture() const override {
        if (!initialized_) {
            return false;
        }
        ImGui::SetCurrentContext(context_.get());
        return ImGui::GetIO().WantCaptureMouse;
    }

    [[nodiscard]] bool wants_keyboard_capture() const override {
        if (!initialized_) {
            return false;
        }
        ImGui::SetCurrentContext(context_.get());
        return ImGui::GetIO().WantCaptureKeyboard;
    }

    [[nodiscard]] bool wants_text_input() const override {
        if (!initialized_) {
            return false;
        }
        ImGui::SetCurrentContext(context_.get());
        return ImGui::GetIO().WantTextInput;
    }

private:
    void load_fonts(const std::filesystem::path& assets_dir, float scale) {
        ImGuiIO& io = ImGui::GetIO();
        const std::filesystem::path fonts_dir = assets_dir / "fonts";
        const std::filesystem::path ui_font_path = fonts_dir / "Inter-Regular.ttf";
        const std::filesystem::path mono_font_path = fonts_dir / "JetBrainsMono-Regular.ttf";

        ImFontConfig cfg;
        cfg.OversampleH = 2;
        cfg.OversampleV = 2;

        if (std::filesystem::is_regular_file(ui_font_path)) {
            const std::string p = ui_font_path.string();
            font_body_ = io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(16.0f * scale), &cfg);
            font_heading_ =
                io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(22.0f * scale), &cfg);
            font_title_ = io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(34.0f * scale), &cfg);
        } else {
            ImFontConfig def_cfg;
            def_cfg.SizePixels = std::round(15.0f * scale);
            font_body_ = io.Fonts->AddFontDefault(&def_cfg);
            font_heading_ = font_body_;
            font_title_ = font_body_;
        }

        if (std::filesystem::is_regular_file(mono_font_path)) {
            const std::string p = mono_font_path.string();
            font_mono_ = io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(15.0f * scale), &cfg);
            font_mono_large_ =
                io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(24.0f * scale), &cfg);
        } else {
            font_mono_ = font_body_;
            font_mono_large_ = font_heading_;
        }
    }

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

    static void emit_nav(std::vector<UiAction>& out, UiScreen target) {
        UiAction action;
        action.type = UiAction::Type::NavigateScreen;
        action.target_screen = target;
        out.push_back(std::move(action));
    }

    static void emit_simple(std::vector<UiAction>& out, UiAction::Type type, std::string id = {}) {
        UiAction action;
        action.type = type;
        action.target_id = std::move(id);
        out.push_back(std::move(action));
    }

    [[nodiscard]] float s(float px) const noexcept { return std::round(px * ui_scale_); }

    static std::string_view scenario_name_or_id(std::span<const ScenarioDefinition> scenarios,
                                                std::string_view id) noexcept {
        for (const ScenarioDefinition& sc : scenarios) {
            if (sc.id == id) {
                return sc.name;
            }
        }
        return id;
    }

    static std::string format_ttk(float ttk_ms) {
        if (!std::isfinite(ttk_ms) || ttk_ms <= 0.5f) {
            return "-";
        }
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%.0f ms", static_cast<double>(ttk_ms));
        return std::string(buf);
    }

    // Shared modern sidebar shell used across Dashboard, Scenarios, Stats, and Settings.
    bool begin_app_shell(UiScreen active_screen, const UiFrameState& state,
                         std::vector<UiAction>& out) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        constexpr ImGuiWindowFlags kShellFlags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
        const bool open = ImGui::Begin("##AppShell", nullptr, kShellFlags);
        ImGui::PopStyleVar(3);
        if (!open) {
            ImGui::End();
            return false;
        }

        const float sidebar_w = s(248.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kPalette.sidebar_bg);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        if (ImGui::BeginChild("##Sidebar", ImVec2(sidebar_w, 0.0f), ImGuiChildFlags_Borders)) {
            ImGui::Dummy(ImVec2(0.0f, s(10.0f)));
            ImGui::Indent(s(16.0f));

            push_font_safe(font_heading_);
            ImGui::TextColored(kPalette.cyan, "AIMTRAINER");
            pop_font_safe(font_heading_);
            ImGui::TextDisabled("VULKAN 1.3  |  RAW INPUT");
            ImGui::Dummy(ImVec2(0.0f, s(14.0f)));
            ImGui::Unindent(s(16.0f));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, s(10.0f)));

            const auto nav_item = [&](const char* label, UiScreen screen) {
                const bool active = (active_screen == screen);
                const float inset = s(12.0f);
                ImGui::Indent(inset);
                const ImVec2 btn_pos = ImGui::GetCursorScreenPos();
                const ImVec2 btn_sz(sidebar_w - 2.0f * inset, s(40.0f));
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
                        ImVec2(btn_pos.x, btn_pos.y + s(7.0f)),
                        ImVec2(btn_pos.x + std::max(3.0f, s(3.5f)), btn_pos.y + btn_sz.y - s(7.0f)),
                        to_u32(kPalette.cyan), 2.0f);
                }
                ImGui::Unindent(inset);
            };

            nav_item("Dashboard", UiScreen::MainMenu);
            nav_item("Scenarios & Playlists", UiScreen::ScenarioBrowser);
            nav_item("Stats & Trends", UiScreen::StatsHistory);
            nav_item("Settings", UiScreen::Settings);

            if (state.live_metrics != nullptr && state.live_metrics->phase == RunPhase::Paused) {
                ImGui::Dummy(ImVec2(0.0f, s(10.0f)));
                const float inset = s(12.0f);
                ImGui::Indent(inset);
                push_accent_button(kPalette.mint);
                if (ImGui::Button("Resume Paused Drill",
                                  ImVec2(sidebar_w - 2.0f * inset, s(38.0f)))) {
                    emit_simple(out, UiAction::Type::ResumeRun);
                }
                pop_accent_button();
                ImGui::Unindent(inset);
            }

            // Pin active sensitivity summary & Quit at bottom of sidebar.
            const float footer_y =
                std::max(ImGui::GetCursorPosY() + s(20.0f), ImGui::GetWindowHeight() - s(142.0f));
            ImGui::SetCursorPosY(footer_y);
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, s(6.0f)));
            const float foot_inset = s(14.0f);
            ImGui::Indent(foot_inset);
            if (state.config != nullptr) {
                ImGui::TextDisabled("ACTIVE PROFILE");
                push_font_safe(font_mono_);
                ImGui::TextColored(kPalette.text_secondary, "%.1f cm/360 | %.0f FOV",
                                   static_cast<double>(state.config->aim.cm_per_360),
                                   static_cast<double>(state.config->aim.fov_degrees));
                pop_font_safe(font_mono_);
            }
            ImGui::Dummy(ImVec2(0.0f, s(6.0f)));
            push_danger_button();
            if (ImGui::Button("Quit Desktop", ImVec2(sidebar_w - 2.0f * foot_inset, s(34.0f)))) {
                emit_simple(out, UiAction::Type::RequestQuit);
            }
            pop_danger_button();
            ImGui::Unindent(foot_inset);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, kPalette.canvas_bg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(s(28.0f), s(24.0f)));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        ImGui::BeginChild("##MainCanvas", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_AlwaysUseWindowPadding);
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
        return true;
    }

    void end_app_shell() {
        ImGui::EndChild();
        ImGui::End();
    }

    void render_mode_badge(ScenarioMode mode) const {
        const ImVec4 col = mode_accent_color(mode);
        const std::string_view lbl = ui::mode_label(mode);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const ImVec2 txt_sz = ImGui::CalcTextSize(lbl.data(), lbl.data() + lbl.size());
        const float pad_x = s(8.0f);
        const float pad_y = s(3.0f);
        const ImVec2 box_sz(txt_sz.x + 2.0f * pad_x, txt_sz.y + 2.0f * pad_y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float rounding = s(5.0f);
        dl->AddRectFilled(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y),
                          mode_accent_u32(mode, 0.16f), rounding);
        dl->AddRect(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y), mode_accent_u32(mode, 0.52f),
                    rounding);
        dl->AddText(ImVec2(pos.x + pad_x, pos.y + pad_y), to_u32(col), lbl.data(),
                    lbl.data() + lbl.size());
        ImGui::Dummy(box_sz);
    }

    void render_tag_pills(const std::vector<std::string>& tags) const {
        if (tags.empty()) {
            return;
        }
        const float pad_x = s(8.0f);
        const float pad_y = s(3.0f);
        const float gap_x = s(6.0f);
        const float rounding = s(5.0f);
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
            dl->AddRect(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y),
                        to_u32(kPalette.border, 0.85f), rounding);
            dl->AddText(ImVec2(pos.x + pad_x, pos.y + pad_y), to_u32(kPalette.text_secondary),
                        tag.c_str());
            ImGui::Dummy(box_sz);
        }
    }

    void render_main_menu(const UiFrameState& state, std::vector<UiAction>& out) {
        if (!begin_app_shell(UiScreen::MainMenu, state, out)) {
            return;
        }

        push_font_safe(font_title_);
        ImGui::TextUnformatted("Training Dashboard");
        pop_font_safe(font_title_);
        ImGui::TextDisabled(
            "Uncapped Vulkan 1.3 (vkforge) pipeline with raw unaccelerated mouse input. Pick a "
            "map, weapon, and drill.");
        ImGui::Dummy(ImVec2(0.0f, s(8.0f)));

        // Quick Arena & Weapon Loadout bar right on the Dashboard (auto-sizes & wraps cleanly).
        if (state.config != nullptr) {
            AppConfig quick_cfg = *state.config;
            bool quick_changed = false;
            if (ImGui::BeginChild("##QuickLoadout", ImVec2(0.0f, 0.0f),
                                  ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                                  ImGuiWindowFlags_NoScrollbar)) {
                const float avail_row_w = ImGui::GetContentRegionAvail().x;
                const float arena_w = std::min(s(235.0f), std::max(s(140.0f), avail_row_w * 0.45f));
                const float weapon_w =
                    std::min(s(215.0f), std::max(s(140.0f), avail_row_w * 0.40f));
                const bool wrap_weapon_row = avail_row_w < s(660.0f);

                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("ARENA");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(arena_w);
                quick_changed |= combo_named_option("##DashArena", kArenaOptions,
                                                    quick_cfg.video.selected_arena);
                if (!wrap_weapon_row) {
                    ImGui::SameLine(0.0f, s(18.0f));
                }
                quick_changed |=
                    ImGui::Checkbox("Show Weapon (V)", &quick_cfg.video.viewmodel_enabled);
                if (quick_cfg.video.viewmodel_enabled) {
                    ImGui::SameLine(0.0f, s(14.0f));
                    ImGui::SetNextItemWidth(weapon_w);
                    quick_changed |= combo_named_option("##DashWeapon", kWeaponOptions,
                                                        quick_cfg.video.viewmodel_weapon);
                }
            }
            ImGui::EndChild();
            if (quick_changed) {
                UiAction act;
                act.type = UiAction::Type::UpdateConfig;
                act.updated_config = quick_cfg;
                out.push_back(std::move(act));
            }
            ImGui::Dummy(ImVec2(0.0f, s(8.0f)));
        }

        // Featured drills section header with quick link to the full catalog.
        push_font_safe(font_heading_);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Featured Drills");
        pop_font_safe(font_heading_);
        ImGui::SameLine();
        const float browse_btn_w = s(190.0f);
        ImGui::SetCursorPosX(
            std::max(ImGui::GetCursorPosX(),
                     ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - browse_btn_w));
        char browse_lbl[48]{};
        std::snprintf(browse_lbl, sizeof(browse_lbl), "Browse All %zu Drills",
                      state.scenarios.size());
        if (ImGui::Button(browse_lbl, ImVec2(browse_btn_w, s(32.0f)))) {
            emit_nav(out, UiScreen::ScenarioBrowser);
        }
        ImGui::Dummy(ImVec2(0.0f, s(4.0f)));

        const float avail_w = ImGui::GetContentRegionAvail().x;
        const int cols = avail_w >= s(860.0f) ? 3 : 2;
        const std::size_t max_featured = cols == 3 ? 9u : 8u;
        const float gap = s(14.0f);
        const float card_w =
            (avail_w - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        const float card_h = s(248.0f);
        const float btn_h = s(34.0f);
        const float pad_y = ImGui::GetStyle().WindowPadding.y;
        const float stats_h = ImGui::GetTextLineHeight() + s(6.0f);
        const float footer_reserve = btn_h + stats_h + s(12.0f);

        std::size_t idx = 0;
        for (const ScenarioDefinition& sc : state.scenarios) {
            if (idx > 0 && (idx % static_cast<std::size_t>(cols)) != 0) {
                ImGui::SameLine(0.0f, gap);
            }
            ImGui::PushID(sc.id.c_str());
            const ImVec2 card_pos = ImGui::GetCursorScreenPos();
            if (ImGui::BeginChild("##Card", ImVec2(card_w, card_h), ImGuiChildFlags_Borders,
                                  ImGuiWindowFlags_NoScrollbar |
                                      ImGuiWindowFlags_NoScrollWithMouse)) {
                // Mode-colored top accent stripe.
                ImGui::GetWindowDrawList()->AddRectFilled(
                    ImVec2(card_pos.x + 1.0f, card_pos.y + 1.0f),
                    ImVec2(card_pos.x + card_w - 1.0f, card_pos.y + s(4.5f)),
                    mode_accent_u32(sc.mode, 0.92f), 4.0f);

                ImGui::Dummy(ImVec2(0.0f, s(2.0f)));
                render_mode_badge(sc.mode);
                ImGui::SameLine(0.0f, s(8.0f));
                ImGui::AlignTextToFramePadding();
                push_font_safe(font_mono_);
                ImGui::TextDisabled("%.0fs", static_cast<double>(sc.duration_seconds));
                pop_font_safe(font_mono_);

                push_font_safe(font_heading_);
                ImGui::TextWrapped("%s", sc.name.c_str());
                pop_font_safe(font_heading_);

                // Clip description to an integer number of whole text lines so long wrapped copy
                // never slices a line horizontally or overlaps the stats footer / Launch button.
                const float line_h = ImGui::GetTextLineHeightWithSpacing();
                const float avail_desc =
                    std::max(line_h, ImGui::GetContentRegionAvail().y - footer_reserve);
                const float whole_lines = std::max(
                    1.0f, std::floor((avail_desc + ImGui::GetStyle().ItemSpacing.y) / line_h));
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
                const float stats_y = btn_y - stats_h - s(4.0f);
                ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), stats_y));
                if (state.stats_store != nullptr) {
                    const auto agg = state.stats_store->aggregate_for_scenario(sc.id);
                    push_font_safe(font_mono_);
                    if (agg.total_runs > 0) {
                        ImGui::TextDisabled("PB %.0f  |  AVG %.0f  |  %u RUNS", agg.best_score,
                                            agg.average_score, agg.total_runs);
                    } else {
                        ImGui::TextDisabled("NO RUNS RECORDED YET");
                    }
                    pop_font_safe(font_mono_);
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

        ImGui::Dummy(ImVec2(0.0f, s(18.0f)));
        push_font_safe(font_heading_);
        ImGui::TextUnformatted("Starter Playlists");
        pop_font_safe(font_heading_);
        ImGui::Spacing();

        const float pl_btn_w = s(160.0f);
        const float pl_btn_h = s(36.0f);
        for (const PlaylistDefinition& pl : state.playlists) {
            ImGui::PushID(pl.id.c_str());
            if (ImGui::BeginChild("##PlRow", ImVec2(0.0f, 0.0f),
                                  ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                                  ImGuiWindowFlags_NoScrollbar |
                                      ImGuiWindowFlags_NoScrollWithMouse)) {
                const float text_w =
                    std::max(s(140.0f), ImGui::GetContentRegionAvail().x - pl_btn_w - s(18.0f));
                ImGui::BeginGroup();
                push_font_safe(font_heading_);
                ImGui::TextUnformatted(pl.name.c_str());
                pop_font_safe(font_heading_);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
                ImGui::TextDisabled("%zu drill(s)  |  %s", pl.entries.size(),
                                    pl.description.c_str());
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
        ImGui::Dummy(ImVec2(0.0f, s(16.0f)));

        end_app_shell();
    }

    void render_scenario_browser(const UiFrameState& state, std::vector<UiAction>& out) {
        if (!begin_app_shell(UiScreen::ScenarioBrowser, state, out)) {
            return;
        }

        push_font_safe(font_title_);
        ImGui::TextUnformatted("Scenarios & Playlists");
        pop_font_safe(font_title_);
        ImGui::Spacing();

        if (ImGui::BeginTabBar("##BrowserTabs")) {
            if (ImGui::BeginTabItem("Scenarios")) {
                ImGui::Spacing();
                const float filter_avail_w = ImGui::GetContentRegionAvail().x;
                const float search_w =
                    std::min(s(320.0f), std::max(s(180.0f), filter_avail_w * 0.42f));
                ImGui::SetNextItemWidth(search_w);
                ImGui::InputTextWithHint("##Search", "Search name, tag, or description...",
                                         search_buffer_.data(), search_buffer_.size());

                const bool wrap_filters = filter_avail_w < s(780.0f);
                if (!wrap_filters) {
                    ImGui::SameLine();
                }

                const auto mode_pill = [&](const char* label, std::optional<ScenarioMode> m) {
                    const bool selected = (mode_filter_ == m);
                    if (selected) {
                        push_accent_button(m.has_value() ? mode_accent_color(*m) : kPalette.cyan);
                    }
                    if (ImGui::Button(label)) {
                        mode_filter_ = m;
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
                const std::string_view query(search_buffer_.data());
                std::vector<const ScenarioDefinition*> filtered;
                filtered.reserve(state.scenarios.size());
                const ScenarioDefinition* selected_scenario = nullptr;
                for (const ScenarioDefinition& sc : state.scenarios) {
                    if (ui::matches_scenario_filter(sc, query, mode_filter_)) {
                        filtered.push_back(&sc);
                        if (selected_scenario_id_ == sc.id) {
                            selected_scenario = &sc;
                        }
                    }
                }
                // Auto-select first matching scenario whenever the active filter hides the old one.
                if (selected_scenario == nullptr && !filtered.empty()) {
                    selected_scenario = filtered.front();
                    selected_scenario_id_ = selected_scenario->id;
                }

                if (ImGui::BeginChild("##ScenarioList", ImVec2(list_w, 0.0f),
                                      ImGuiChildFlags_Borders)) {
                    for (const ScenarioDefinition* sp : filtered) {
                        const ScenarioDefinition& sc = *sp;
                        const bool is_sel = (selected_scenario_id_ == sc.id);
                        ImGui::PushID(sc.id.c_str());
                        const float row_h = s(38.0f);
                        if (ImGui::Selectable("##row", is_sel, 0, ImVec2(0.0f, row_h))) {
                            selected_scenario_id_ = sc.id;
                            selected_scenario = &sc;
                        }
                        const ImVec2 row_min = ImGui::GetItemRectMin();
                        const ImVec2 row_max = ImGui::GetItemRectMax();
                        const float row_mid_y = (row_min.y + row_max.y) * 0.5f;
                        ImDrawList* dl = ImGui::GetWindowDrawList();

                        const float dot_radius = 4.5f * ui_scale_;
                        const float dot_cx = row_min.x + s(12.0f) + dot_radius;
                        dl->AddCircleFilled(ImVec2(dot_cx, row_mid_y), dot_radius,
                                            mode_accent_u32(sc.mode, 1.0f), 16);

                        char dur_buf[24]{};
                        std::snprintf(dur_buf, sizeof(dur_buf), "%.0fs",
                                      static_cast<double>(sc.duration_seconds));
                        ImFont* mono = font_mono_ != nullptr ? font_mono_ : ImGui::GetFont();
                        const float mono_sz = mono->FontSize;
                        const ImVec2 dur_sz = mono->CalcTextSizeA(
                            mono_sz, std::numeric_limits<float>::max(), 0.0f, dur_buf);
                        const float dur_x = row_max.x - s(12.0f) - dur_sz.x;
                        const float dur_y = row_mid_y - dur_sz.y * 0.5f;
                        dl->AddText(mono, mono_sz, ImVec2(dur_x, dur_y),
                                    ImGui::GetColorU32(ImGuiCol_TextDisabled), dur_buf);

                        ImFont* body = font_body_ != nullptr ? font_body_ : ImGui::GetFont();
                        const float body_sz = body->FontSize;
                        const float label_x = dot_cx + dot_radius + s(10.0f);
                        const float label_y = row_mid_y - body_sz * 0.5f;
                        const ImVec4 label_clip(label_x, row_min.y,
                                                std::max(label_x, dur_x - s(8.0f)), row_max.y);
                        dl->AddText(body, body_sz, ImVec2(label_x, label_y),
                                    ImGui::GetColorU32(ImGuiCol_Text), sc.name.c_str(), nullptr,
                                    0.0f, &label_clip);
                        ImGui::PopID();
                    }
                }
                ImGui::EndChild();

                ImGui::SameLine(0.0f, s(14.0f));
                if (ImGui::BeginChild("##ScenarioDetail", ImVec2(0.0f, 0.0f),
                                      ImGuiChildFlags_Borders)) {
                    if (selected_scenario != nullptr) {
                        render_mode_badge(selected_scenario->mode);
                        ImGui::SameLine(0.0f, s(10.0f));
                        ImGui::AlignTextToFramePadding();
                        push_font_safe(font_mono_);
                        ImGui::TextDisabled(
                            "DURATION %.0fs",
                            static_cast<double>(selected_scenario->duration_seconds));
                        pop_font_safe(font_mono_);
                        ImGui::Dummy(ImVec2(0.0f, s(6.0f)));

                        push_font_safe(font_title_);
                        ImGui::TextWrapped("%s", selected_scenario->name.c_str());
                        pop_font_safe(font_title_);
                        ImGui::TextWrapped("%s", selected_scenario->description.c_str());

                        if (!selected_scenario->tags.empty()) {
                            ImGui::Spacing();
                            render_tag_pills(selected_scenario->tags);
                        }

                        if (state.stats_store != nullptr) {
                            const auto agg =
                                state.stats_store->aggregate_for_scenario(selected_scenario->id);
                            const std::string best_ttk_str = format_ttk(agg.best_ttk_ms);
                            ImGui::Spacing();
                            ImGui::Separator();
                            ImGui::Spacing();
                            push_font_safe(font_mono_);
                            ImGui::Text("RUNS %-4u   BEST %-8.1f   AVG %-8.1f", agg.total_runs,
                                        agg.best_score, agg.average_score);
                            ImGui::Text("BEST ACC %.1f%%   |   BEST TTK %s",
                                        static_cast<double>(agg.best_accuracy_percent),
                                        best_ttk_str.c_str());
                            pop_font_safe(font_mono_);
                        }

                        ImGui::Dummy(ImVec2(0.0f, s(16.0f)));
                        push_accent_button(mode_accent_color(selected_scenario->mode));
                        if (ImGui::Button("Play Scenario", ImVec2(s(220.0f), s(44.0f)))) {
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
                        push_font_safe(font_heading_);
                        ImGui::TextUnformatted(pl.name.c_str());
                        pop_font_safe(font_heading_);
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
                        if (ImGui::Button("Start Playlist", ImVec2(s(176.0f), s(36.0f)))) {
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

    void render_playlist_runner(const UiFrameState& state, std::vector<UiAction>& out) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(s(440.0f), 0.0f),
                                            ImVec2(s(540.0f), vp->Size.y * 0.85f));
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
            push_font_safe(font_heading_);
            ImGui::TextUnformatted(ps.playlist_name.c_str());
            pop_font_safe(font_heading_);
            push_font_safe(font_mono_);
            ImGui::Text("Drill %zu / %zu  (Run %u / %u)", ps.entry_index + 1, ps.total_entries,
                        ps.current_repeat + 1, std::max(1u, ps.total_repeats));
            pop_font_safe(font_mono_);
            ImGui::Spacing();
            push_accent_button(kPalette.cyan);
            if (ImGui::Button("Start / Next Drill", ImVec2(s(200.0f), s(40.0f)))) {
                emit_simple(out, UiAction::Type::AdvancePlaylist);
            }
            pop_accent_button();
            ImGui::SameLine();
        }
        if (ImGui::Button("Back to Menu", ImVec2(s(140.0f), s(40.0f)))) {
            emit_simple(out, UiAction::Type::AbortToMenu);
        }
        ImGui::End();
    }

    void render_in_game_hud(const UiFrameState& state) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImDrawList* bg_draw = ImGui::GetBackgroundDrawList();
        const math::vec2 center{vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f};

        const CrosshairConfig default_xhair;
        const CrosshairConfig& xhair =
            state.config != nullptr ? state.config->crosshair : default_xhair;
        const bool on_target =
            state.live_metrics != nullptr && state.live_metrics->crosshair_on_target;
        draw_crosshair_and_hitmarker(bg_draw, center, xhair, state.hitmarker_alpha,
                                     state.hitmarker_kill, on_target);

        constexpr ImGuiWindowFlags kHudFlags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;

        float top_pill_bottom_y = vp->Pos.y + s(18.0f);
        // Top-center glass telemetry pill with JetBrains Mono KPIs.
        if (state.live_metrics != nullptr) {
            const LiveMetrics& m = *state.live_metrics;
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + s(18.0f)),
                                    ImGuiCond_Always, ImVec2(0.5f, 0.0f));
            ImGui::SetNextWindowBgAlpha(0.78f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(s(22.0f), s(10.0f)));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, s(14.0f));
            if (ImGui::Begin("##HudTopPill", nullptr, kHudFlags)) {
                const auto metric_col = [&](const char* label, const char* value,
                                            const ImVec4& col) {
                    ImGui::BeginGroup();
                    ImGui::TextDisabled("%s", label);
                    push_font_safe(font_mono_large_);
                    ImGui::TextColored(col, "%s", value);
                    pop_font_safe(font_mono_large_);
                    ImGui::EndGroup();
                };

                const std::string timer = ui::format_timer_mmss(m.time_remaining_s);
                char score_buf[32]{};
                std::snprintf(score_buf, sizeof(score_buf), "%.0f", m.score);

                const float acc_val = (m.mode == ScenarioMode::Tracking)
                                          ? m.time_on_target_percent()
                                          : m.accuracy_percent();
                char acc_buf[32]{};
                std::snprintf(acc_buf, sizeof(acc_buf), "%.1f%%", static_cast<double>(acc_val));

                char kills_buf[32]{};
                std::snprintf(kills_buf, sizeof(kills_buf), "%u", m.kills);

                const float col_gap = s(28.0f);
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
                ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + s(18.0f), vp->Pos.y + s(18.0f)),
                                        ImGuiCond_Always, ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowBgAlpha(0.72f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(s(14.0f), s(8.0f)));
                if (ImGui::Begin("##PlaylistBadge", nullptr, kHudFlags)) {
                    ImGui::TextDisabled("%s", ps.playlist_name.c_str());
                    push_font_safe(font_mono_);
                    ImGui::TextColored(kPalette.cyan, "DRILL %zu/%zu  (RUN %u/%u)",
                                       ps.entry_index + 1, ps.total_entries, ps.current_repeat + 1,
                                       std::max(1u, ps.total_repeats));
                    pop_font_safe(font_mono_);
                }
                ImGui::End();
                ImGui::PopStyleVar();
            }

            // Center countdown badge during Countdown phase.
            if (m.phase == RunPhase::Countdown && m.countdown_remaining_s > 0.0f) {
                const int val = static_cast<int>(std::ceil(m.countdown_remaining_s));
                char buf[16]{};
                std::snprintf(buf, sizeof(buf), "%d", val);
                const float cd_offset = s(84.0f);
                const float cd_radius = s(34.0f);
                bg_draw->AddCircleFilled(ImVec2(center.x, center.y - cd_offset), cd_radius,
                                         to_u32(kPalette.sidebar_bg, 0.78f), 32);
                bg_draw->AddCircle(ImVec2(center.x, center.y - cd_offset), cd_radius,
                                   to_u32(kPalette.cyan, 0.88f), 32, std::max(2.0f, s(2.0f)));

                ImGui::SetNextWindowPos(ImVec2(center.x, center.y - cd_offset), ImGuiCond_Always,
                                        ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowBgAlpha(0.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
                if (ImGui::Begin("##Countdown", nullptr, kHudFlags)) {
                    push_font_safe(font_title_);
                    ImGui::TextColored(kPalette.cyan, "%s", buf);
                    pop_font_safe(font_title_);
                }
                ImGui::End();
                ImGui::PopStyleVar();
            }

            // Optional magazine/reload indicator.
            if (m.magazine_capacity > 0u) {
                ImGui::SetNextWindowPos(
                    ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y - s(42.0f)),
                    ImGuiCond_Always, ImVec2(0.5f, 1.0f));
                ImGui::SetNextWindowBgAlpha(0.75f);
                if (ImGui::Begin("##AmmoPill", nullptr, kHudFlags)) {
                    push_font_safe(font_mono_);
                    if (m.reloading) {
                        ImGui::TextColored(kPalette.amber, "RELOADING...");
                    } else {
                        ImGui::Text("AMMO %u / %u", m.ammo_in_magazine, m.magazine_capacity);
                    }
                    pop_font_safe(font_mono_);
                }
                ImGui::End();
            }
        }

        // Top-right monospace performance telemetry pill (drops below top pill on narrow screens).
        const bool show_fps = state.config == nullptr || state.config->video.show_fps_overlay;
        const bool show_graph = state.config != nullptr && state.config->video.show_frametime_graph;
        if (state.timing != nullptr && (show_fps || show_graph)) {
            const float perf_y =
                vp->Size.x < s(960.0f) ? (top_pill_bottom_y + s(8.0f)) : (vp->Pos.y + s(18.0f));
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - s(18.0f), perf_y),
                                    ImGuiCond_Always, ImVec2(1.0f, 0.0f));
            ImGui::SetNextWindowBgAlpha(0.72f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(s(14.0f), s(8.0f)));
            if (ImGui::Begin("##PerfBadge", nullptr, kHudFlags)) {
                if (show_fps) {
                    push_font_safe(font_mono_);
                    ImGui::TextColored(kPalette.mint, "%.0f FPS",
                                       static_cast<double>(state.timing->fps_instant));
                    ImGui::SameLine();
                    ImGui::TextDisabled("|  %.2f ms",
                                        static_cast<double>(state.timing->frame_time_ms));
                    pop_font_safe(font_mono_);
                }
                if (show_graph && frame_history_.count() > 1) {
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    const ImVec2 sz(s(176.0f), s(46.0f));
                    const auto samples = frame_history_.ordered_samples();
                    draw_sparkline(ImGui::GetWindowDrawList(), p, sz, samples,
                                   to_u32(kPalette.cyan, 0.94f), to_u32(kPalette.chart_bg),
                                   ui_scale_);
                    ImGui::Dummy(sz);
                }
            }
            ImGui::End();
            ImGui::PopStyleVar();
        }

        // Subtle bottom-left control hints while in active HUD.
        if (state.screen == UiScreen::InGameHud) {
            const bool has_magazine = state.active_scenario != nullptr &&
                                      state.active_scenario->weapon.magazine_size > 0u;
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + s(18.0f), vp->Pos.y + vp->Size.y - s(18.0f)),
                                    ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::SetNextWindowBgAlpha(0.45f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(s(12.0f), s(6.0f)));
            if (ImGui::Begin("##HudHints", nullptr, kHudFlags)) {
                push_font_safe(font_mono_);
                ImGui::TextDisabled(has_magazine ? "ESC Pause  |  R Reload  |  V Weapon"
                                                 : "ESC Pause  |  R Restart  |  V Weapon");
                pop_font_safe(font_mono_);
            }
            ImGui::End();
            ImGui::PopStyleVar();
        }
    }

    void render_modal_backdrop(float alpha) const {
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

    void render_pause_overlay(const UiFrameState& state, std::vector<UiAction>& out) {
        render_modal_backdrop(0.70f);
        const ImGuiViewport* vp = ImGui::GetMainViewport();

        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(s(390.0f), 0.0f),
                                            ImVec2(s(450.0f), vp->Size.y * 0.85f));
        if (!ImGui::Begin("##PausedModal", nullptr,
                          ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                              ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                              ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::End();
            return;
        }
        ImGui::TextDisabled("PAUSED");
        if (state.active_scenario != nullptr) {
            push_font_safe(font_heading_);
            ImGui::TextWrapped("%s", state.active_scenario->name.c_str());
            pop_font_safe(font_heading_);
            ImGui::Spacing();
        }
        const float btn_h = s(40.0f);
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
                pause_changed |= combo_named_option("##PauseWeapon", kWeaponOptions,
                                                    pause_cfg.video.viewmodel_weapon);
            }
            ImGui::TextDisabled("Arena Map");
            ImGui::SetNextItemWidth(-1.0f);
            pause_changed |=
                combo_named_option("##PauseArena", kArenaOptions, pause_cfg.video.selected_arena);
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

    void render_post_run_summary(const UiFrameState& state, std::vector<UiAction>& out) {
        render_modal_backdrop(0.66f);
        const ImGuiViewport* vp = ImGui::GetMainViewport();

        const float max_modal_w = std::min(vp->Size.x - s(40.0f), s(640.0f));
        const float min_modal_w = std::min(max_modal_w, s(480.0f));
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
            ImGui::SameLine(0.0f, s(12.0f));
            push_font_safe(font_mono_);
            ImGui::TextColored(kPalette.cyan, "%s  |  Drill %zu/%zu (Run %u/%u)",
                               ps.playlist_name.c_str(), ps.entry_index + 1, ps.total_entries,
                               ps.current_repeat + 1, std::max(1u, ps.total_repeats));
            pop_font_safe(font_mono_);
        }
        ImGui::Spacing();

        if (state.post_run_summary != nullptr) {
            const RunSummary& r = *state.post_run_summary;
            render_mode_badge(r.mode);
            ImGui::Spacing();
            push_font_safe(font_title_);
            ImGui::TextWrapped("%s", r.scenario_name.c_str());
            pop_font_safe(font_title_);

            bool is_new_pb = false;
            std::vector<float> recent_scores;
            if (state.stats_store != nullptr) {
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
                is_new_pb =
                    (r.final_score > 0.0) && (!had_prior || r.final_score > prior_best + 1.0e-3);

                const std::size_t start = all_runs.size() > 25u ? all_runs.size() - 25u : 0u;
                recent_scores.reserve(all_runs.size() - start);
                for (std::size_t i = start; i < all_runs.size(); ++i) {
                    recent_scores.push_back(static_cast<float>(all_runs[i].final_score));
                }
            }

            push_font_safe(font_mono_large_);
            ImGui::TextColored(kPalette.cyan, "SCORE  %.1f", r.final_score);
            pop_font_safe(font_mono_large_);
            if (is_new_pb) {
                ImGui::SameLine();
                ImGui::TextColored(kPalette.mint, "   NEW PERSONAL BEST!");
            }
            ImGui::Separator();
            ImGui::Spacing();

            push_font_safe(font_mono_);
            if (r.mode == ScenarioMode::Tracking) {
                ImGui::Text("Time on Target: %.1f%%",
                            static_cast<double>(r.time_on_target_percent));
            } else {
                const std::string ttk_str = format_ttk(r.average_ttk_ms);
                ImGui::TextWrapped("Accuracy: %.1f%% (%u/%u)   |   Kills: %u   |   Avg TTK: %s",
                                   static_cast<double>(r.accuracy_percent), r.shots_hit,
                                   r.shots_fired, r.kills, ttk_str.c_str());
            }
            ImGui::TextDisabled("cm/360: %.1f   |   FOV: %.1f deg",
                                static_cast<double>(r.cm_per_360),
                                static_cast<double>(r.fov_degrees));
            pop_font_safe(font_mono_);

            if (!recent_scores.empty()) {
                ImGui::Spacing();
                ImGui::TextDisabled("Recent Score Trend (%zu runs)", recent_scores.size());
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const ImVec2 sz(ImGui::GetContentRegionAvail().x, s(112.0f));
                draw_sparkline(ImGui::GetWindowDrawList(), p, sz, recent_scores,
                               to_u32(kPalette.mint), to_u32(kPalette.chart_bg), ui_scale_);
                ImGui::Dummy(sz);
            }
        }

        ImGui::Spacing();
        const bool in_playlist = state.playlist_state != nullptr && state.playlist_state->active;
        const int btn_count = in_playlist ? 3 : 2;
        const float btn_gap = ImGui::GetStyle().ItemSpacing.x;
        const float btn_w = std::max(s(120.0f), (ImGui::GetContentRegionAvail().x -
                                                 btn_gap * static_cast<float>(btn_count - 1)) /
                                                    static_cast<float>(btn_count));
        const float btn_h = s(40.0f);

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

    void render_settings(const UiFrameState& state, std::vector<UiAction>& out) {
        // Keep draft synchronized with live config so hotkey/pause changes stay consistent.
        if (state.config != nullptr) {
            draft_config_ = *state.config;
        } else if (!draft_config_.has_value()) {
            draft_config_ = AppConfig{};
        }
        AppConfig& cfg = *draft_config_;

        if (!begin_app_shell(UiScreen::Settings, state, out)) {
            return;
        }

        push_font_safe(font_title_);
        ImGui::TextUnformatted("Settings");
        pop_font_safe(font_title_);
        ImGui::Spacing();

        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const float max_ctrl_w = std::max(s(180.0f), ImGui::GetContentRegionAvail().x * 0.55f);
        const auto ctrl_w = [&](float base_px) {
            return std::min(s(base_px), max_ctrl_w);
        };

        bool changed = false;
        if (ImGui::BeginTabBar("##SettingsTabs")) {
            if (ImGui::BeginTabItem("Aim & Sensitivity")) {
                ImGui::Spacing();
                ImGui::SetNextItemWidth(ctrl_w(360.0f));
                changed |=
                    ImGui::SliderFloat("cm / 360", &cfg.aim.cm_per_360, 1.0f, 300.0f, "%.2f cm");
                ImGui::SetNextItemWidth(ctrl_w(220.0f));
                if (ImGui::InputFloat("Mouse DPI", &cfg.aim.mouse_dpi, 50.0f, 200.0f, "%.0f")) {
                    cfg.aim.mouse_dpi = math::clamp(cfg.aim.mouse_dpi, 50.0f, 64000.0f);
                    changed = true;
                }

                const float deg_per_cnt =
                    ui::degrees_per_mouse_count(cfg.aim.cm_per_360, cfg.aim.mouse_dpi);
                push_font_safe(font_mono_);
                ImGui::TextDisabled("%.5f deg/count   |   %.2f in/360",
                                    static_cast<double>(deg_per_cnt),
                                    static_cast<double>(cfg.aim.cm_per_360 / kCmPerInch));
                pop_font_safe(font_mono_);

                ImGui::Spacing();
                ImGui::SetNextItemWidth(ctrl_w(360.0f));
                changed |= ImGui::SliderFloat("FOV", &cfg.aim.fov_degrees, 20.0f, 160.0f, "%.1f");
                int fov_mode_int = static_cast<int>(cfg.aim.fov_mode);
                const char* fov_modes[] = {"Horizontal (16:9)", "Vertical", "Horizontal (Native)"};
                ImGui::SetNextItemWidth(ctrl_w(260.0f));
                if (ImGui::Combo("FOV Mode", &fov_mode_int, fov_modes, 3)) {
                    cfg.aim.fov_mode = static_cast<FovMode>(fov_mode_int);
                    changed = true;
                }
                const float aspect = vp->Size.y > 1.0f ? (vp->Size.x / vp->Size.y) : (16.0f / 9.0f);
                const float vfov_rad =
                    compute_vertical_fov_rad(cfg.aim.fov_degrees, cfg.aim.fov_mode, aspect);
                push_font_safe(font_mono_);
                ImGui::TextDisabled(
                    "Effective VFOV: %.2f deg   |   HFOV: %.2f deg",
                    static_cast<double>(math::degrees(vfov_rad)),
                    static_cast<double>(compute_horizontal_fov_deg(vfov_rad, aspect)));
                pop_font_safe(font_mono_);

                ImGui::Spacing();
                changed |= ImGui::Checkbox("Invert Y Axis", &cfg.aim.invert_y);
                changed |= ImGui::Checkbox("Raw Mouse Input (Zero Acceleration)",
                                           &cfg.aim.raw_mouse_input);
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
                changed |=
                    ImGui::SliderFloat("Outline (px)", &cfg.crosshair.outline_px, 0.0f, 8.0f);
                ImGui::SetNextItemWidth(ctrl_w(320.0f));
                changed |= ImGui::ColorEdit4("Color", &cfg.crosshair.color.x);
                ImGui::SetNextItemWidth(ctrl_w(320.0f));
                changed |= ImGui::ColorEdit4("Outline Color", &cfg.crosshair.outline_color.x);
                changed |= ImGui::Checkbox("Hitmarkers", &cfg.crosshair.hitmarker_enabled);
                if (cfg.crosshair.hitmarker_enabled) {
                    ImGui::SetNextItemWidth(ctrl_w(320.0f));
                    changed |=
                        ImGui::ColorEdit4("Hitmarker Color", &cfg.crosshair.hitmarker_color.x);
                    ImGui::SetNextItemWidth(ctrl_w(320.0f));
                    changed |= ImGui::ColorEdit4("Kill Hitmarker Color",
                                                 &cfg.crosshair.kill_hitmarker_color.x);
                }

                ImGui::Spacing();
                ImGui::TextDisabled("Live Preview");
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const ImVec2 box_sz(s(220.0f), s(132.0f));
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(p, ImVec2(p.x + box_sz.x, p.y + box_sz.y),
                                  to_u32(kPalette.chart_bg), s(10.0f));
                dl->AddRect(p, ImVec2(p.x + box_sz.x, p.y + box_sz.y), to_u32(kPalette.border),
                            s(10.0f));
                draw_crosshair_and_hitmarker(dl, {p.x + box_sz.x * 0.5f, p.y + box_sz.y * 0.5f},
                                             cfg.crosshair, 0.0f, false, false);
                ImGui::Dummy(box_sz);
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Video")) {
                ImGui::Spacing();
                int win_mode_idx = static_cast<int>(cfg.video.window_mode);
                const char* win_modes[] = {"Windowed", "Windowed Fullscreen", "Fullscreen"};
                ImGui::SetNextItemWidth(ctrl_w(280.0f));
                if (ImGui::Combo("Display Mode (F11)", &win_mode_idx, win_modes, 3)) {
                    cfg.video.window_mode = static_cast<WindowMode>(win_mode_idx);
                    cfg.video.borderless_fullscreen =
                        (cfg.video.window_mode == WindowMode::BorderlessFullscreen);
                    changed = true;
                }

                const bool is_borderless =
                    (cfg.video.window_mode == WindowMode::BorderlessFullscreen);
                const bool is_exclusive =
                    (cfg.video.window_mode == WindowMode::ExclusiveFullscreen);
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
                    const bool matches_native = (cfg.video.width == native_ext.width &&
                                                 cfg.video.height == native_ext.height);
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
                                std::snprintf(item_lbl, sizeof(item_lbl),
                                              "%u x %u @ %.0f Hz (Native)", r.width, r.height,
                                              static_cast<double>(r.refresh_hz));
                            } else {
                                std::snprintf(item_lbl, sizeof(item_lbl), "%u x %u @ %.0f Hz",
                                              r.width, r.height, static_cast<double>(r.refresh_hz));
                            }
                        } else if (r.native) {
                            std::snprintf(item_lbl, sizeof(item_lbl), "%u x %u (Native)", r.width,
                                          r.height);
                        } else {
                            std::snprintf(item_lbl, sizeof(item_lbl), "%u x %u", r.width, r.height);
                        }
                        const bool sel =
                            (cfg.video.width == r.width && cfg.video.height == r.height);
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

                push_font_safe(font_mono_);
                if (state.current_framebuffer_extent.valid()) {
                    ImGui::TextDisabled("Active Output: %u x %u  |  UI Scale: %.0f%%",
                                        state.current_framebuffer_extent.width,
                                        state.current_framebuffer_extent.height,
                                        static_cast<double>(ui_scale_ * 100.0f));
                }
                pop_font_safe(font_mono_);
                if (is_borderless) {
                    ImGui::TextDisabled(
                        "Windowed Fullscreen automatically matches your display's native "
                        "resolution.");
                }
                ImGui::Spacing();

                int pm_int = static_cast<int>(cfg.video.present_mode);
                const char* pms[] = {"Immediate (Uncapped)", "Mailbox (Tear-Free)", "FIFO (VSync)"};
                ImGui::SetNextItemWidth(ctrl_w(280.0f));
                if (ImGui::Combo("Present Mode", &pm_int, pms, 3)) {
                    cfg.video.present_mode = static_cast<PresentMode>(pm_int);
                    changed = true;
                }
                int max_fps = static_cast<int>(cfg.video.max_fps);
                ImGui::SetNextItemWidth(ctrl_w(220.0f));
                if (ImGui::InputInt("Max FPS (0 = Uncapped)", &max_fps, 30, 120)) {
                    if (max_fps <= 0) {
                        cfg.video.max_fps = 0u;
                    } else {
                        cfg.video.max_fps =
                            static_cast<std::uint32_t>(std::clamp(max_fps, 30, 2000));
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
                changed |= combo_named_option("Arena Map", kArenaOptions, cfg.video.selected_arena);
                changed |=
                    ImGui::Checkbox("Show Weapon Viewmodel (V)", &cfg.video.viewmodel_enabled);
                ImGui::BeginDisabled(!cfg.video.viewmodel_enabled);
                ImGui::SetNextItemWidth(ctrl_w(280.0f));
                changed |=
                    combo_named_option("Weapon Model", kWeaponOptions, cfg.video.viewmodel_weapon);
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
                changed |=
                    ImGui::SliderFloat("Master Volume", &cfg.audio.master_volume, 0.0f, 2.0f);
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
        const bool explicit_save = ImGui::Button("Save Settings", ImVec2(s(190.0f), s(40.0f)));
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

    void render_stats_history(const UiFrameState& state, std::vector<UiAction>& out) {
        if (!begin_app_shell(UiScreen::StatsHistory, state, out)) {
            return;
        }

        push_font_safe(font_title_);
        ImGui::TextUnformatted("Stats & Progression");
        pop_font_safe(font_title_);
        ImGui::Spacing();

        if (state.stats_store == nullptr) {
            ImGui::TextDisabled("Stats store is unavailable.");
            end_app_shell();
            return;
        }

        const bool stats_id_exists = std::any_of(
            state.scenarios.begin(), state.scenarios.end(),
            [this](const ScenarioDefinition& sc) { return sc.id == stats_scenario_id_; });
        if ((!stats_id_exists || stats_scenario_id_.empty()) && !state.scenarios.empty()) {
            stats_scenario_id_ = state.scenarios[0].id;
        }

        const std::string preview_name(scenario_name_or_id(state.scenarios, stats_scenario_id_));
        ImGui::SetNextItemWidth(s(280.0f));
        if (ImGui::BeginCombo("Scenario", preview_name.c_str())) {
            for (const ScenarioDefinition& sc : state.scenarios) {
                ImGui::PushID(sc.id.c_str());
                const bool sel = (stats_scenario_id_ == sc.id);
                if (ImGui::Selectable(sc.name.c_str(), sel)) {
                    stats_scenario_id_ = sc.id;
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
        const ScenarioAggregateStats agg =
            state.stats_store->aggregate_for_scenario(stats_scenario_id_);
        const std::string best_ttk_str = format_ttk(agg.best_ttk_ms);
        push_font_safe(font_mono_);
        ImGui::TextWrapped(
            "RUNS %u   |   BEST %.1f   |   AVG %.1f   |   BEST ACC %.1f%%   |   BEST TTK %s",
            agg.total_runs, agg.best_score, agg.average_score,
            static_cast<double>(agg.best_accuracy_percent), best_ttk_str.c_str());
        pop_font_safe(font_mono_);

        const auto runs = state.stats_store->query_runs(stats_scenario_id_, 100);
        std::vector<float> scores;
        std::vector<float> accs;
        scores.reserve(runs.size());
        accs.reserve(runs.size());
        for (const RunSummary& r : runs) {
            scores.push_back(static_cast<float>(r.final_score));
            accs.push_back(r.mode == ScenarioMode::Tracking ? r.time_on_target_percent
                                                            : r.accuracy_percent);
        }

        ImGui::Spacing();
        const float chart_gap = s(16.0f);
        const float chart_w =
            std::max(s(240.0f), (ImGui::GetContentRegionAvail().x - chart_gap) * 0.5f);
        const float chart_h = s(184.0f);
        const float spark_h = s(120.0f);
        if (ImGui::BeginChild("##ScoreChart", ImVec2(chart_w, chart_h), ImGuiChildFlags_Borders,
                              ImGuiWindowFlags_NoScrollbar)) {
            ImGui::TextDisabled("Score Progression");
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 sz(
                ImGui::GetContentRegionAvail().x,
                std::min(spark_h, std::max(s(64.0f), ImGui::GetContentRegionAvail().y)));
            draw_sparkline(ImGui::GetWindowDrawList(), p, sz, scores, to_u32(kPalette.cyan),
                           to_u32(kPalette.chart_bg), ui_scale_);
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
                std::min(spark_h, std::max(s(64.0f), ImGui::GetContentRegionAvail().y)));
            draw_sparkline(ImGui::GetWindowDrawList(), p, sz, accs, to_u32(kPalette.mint),
                           to_u32(kPalette.chart_bg), ui_scale_);
            ImGui::Dummy(sz);
        }
        ImGui::EndChild();

        ImGui::Spacing();
        push_font_safe(font_heading_);
        ImGui::TextUnformatted("Recent Runs");
        pop_font_safe(font_heading_);
        const float table_h = std::max(s(220.0f), ImGui::GetContentRegionAvail().y);
        if (ImGui::BeginTable("##RecentRunsTable", 5,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY,
                              ImVec2(0.0f, table_h))) {
            ImGui::TableSetupColumn("Scenario");
            ImGui::TableSetupColumn("Score");
            ImGui::TableSetupColumn("Acc / ToT");
            ImGui::TableSetupColumn("Kills");
            ImGui::TableSetupColumn("Avg TTK");
            ImGui::TableHeadersRow();

            const auto recent = state.stats_store->query_recent_runs(50);
            for (const RunSummary& r : recent) {
                ImGui::TableNextRow();
                if (ImGui::TableNextColumn()) {
                    ImGui::TextUnformatted(r.scenario_name.c_str());
                }
                if (ImGui::TableNextColumn()) {
                    push_font_safe(font_mono_);
                    ImGui::Text("%.1f", r.final_score);
                    pop_font_safe(font_mono_);
                }
                if (ImGui::TableNextColumn()) {
                    push_font_safe(font_mono_);
                    const float acc = r.mode == ScenarioMode::Tracking ? r.time_on_target_percent
                                                                       : r.accuracy_percent;
                    ImGui::Text("%.1f%%", static_cast<double>(acc));
                    pop_font_safe(font_mono_);
                }
                if (ImGui::TableNextColumn()) {
                    push_font_safe(font_mono_);
                    if (r.mode == ScenarioMode::Tracking && r.kills == 0u) {
                        ImGui::TextDisabled("-");
                    } else {
                        ImGui::Text("%u", r.kills);
                    }
                    pop_font_safe(font_mono_);
                }
                if (ImGui::TableNextColumn()) {
                    push_font_safe(font_mono_);
                    const std::string ttk_str = format_ttk(r.average_ttk_ms);
                    ImGui::TextUnformatted(ttk_str.c_str());
                    pop_font_safe(font_mono_);
                }
            }
            ImGui::EndTable();
        }

        end_app_shell();
    }

    void render_toasts(std::span<const std::string> toasts) {
        if (toasts.empty()) {
            return;
        }
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const float max_toast_w = std::min(vp->Size.x * 0.45f, s(420.0f));
        ImGui::SetNextWindowPos(
            ImVec2(vp->Pos.x + vp->Size.x - s(18.0f), vp->Pos.y + vp->Size.y - s(18.0f)),
            ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f),
                                            ImVec2(max_toast_w, vp->Size.y * 0.4f));
        ImGui::SetNextWindowBgAlpha(0.92f);
        constexpr ImGuiWindowFlags kToastFlags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::Begin("##Toasts", nullptr, kToastFlags)) {
            ImGui::PushTextWrapPos(max_toast_w - ImGui::GetStyle().WindowPadding.x * 2.0f);
            for (const std::string& msg : toasts) {
                ImVec4 col = kPalette.cyan;
                if (ui::contains_case_insensitive(msg, "error") ||
                    ui::contains_case_insensitive(msg, "failed")) {
                    col = kPalette.danger;
                } else if (ui::contains_case_insensitive(msg, "warning") ||
                           ui::contains_case_insensitive(msg, "invalid")) {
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

    bool initialized_ = false;
    bool sdl_backend_ready_ = false;
    bool vulkan_backend_ready_ = false;
    IPlatform* platform_ = nullptr;
    IRenderer* renderer_ = nullptr;
    VkFormat color_format_ = VK_FORMAT_B8G8R8A8_SRGB;
    float ui_scale_ = 1.0f;
    ui::ScopedDescriptorPool descriptor_pool_;
    ScopedImGuiContext context_;

    ImFont* font_body_ = nullptr;
    ImFont* font_heading_ = nullptr;
    ImFont* font_title_ = nullptr;
    ImFont* font_mono_ = nullptr;
    ImFont* font_mono_large_ = nullptr;

    ui::FrameTimeHistory frame_history_;
    std::array<char, 128> search_buffer_{};
    std::optional<ScenarioMode> mode_filter_;
    std::string selected_scenario_id_;
    std::string stats_scenario_id_;
    std::optional<AppConfig> draft_config_;
};

} // namespace

std::unique_ptr<IUi> create_ui() {
    return std::make_unique<ImGuiUi>();
}

} // namespace aim
