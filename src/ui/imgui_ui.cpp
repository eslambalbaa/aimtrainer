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

ImVec4 mode_accent_color(ScenarioMode mode) noexcept {
    switch (mode) {
    case ScenarioMode::Clicking:
        return ImVec4(0.13f, 0.83f, 0.93f, 1.0f); // Electric Cyan
    case ScenarioMode::Tracking:
        return ImVec4(0.06f, 0.82f, 0.56f, 1.0f); // Emerald Mint
    case ScenarioMode::Switching:
        return ImVec4(0.98f, 0.52f, 0.24f, 1.0f); // Warm Coral-Amber
    }
    return ImVec4(0.13f, 0.83f, 0.93f, 1.0f);
}

ImU32 mode_accent_u32(ScenarioMode mode, float alpha = 1.0f) noexcept {
    ImVec4 c = mode_accent_color(mode);
    c.w = alpha;
    return ImGui::ColorConvertFloat4ToU32(c);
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
    colors[ImGuiCol_Text] = ImVec4(0.95f, 0.97f, 0.99f, 1.00f);
    colors[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.62f, 0.72f, 1.00f);
    colors[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.072f, 0.102f, 0.93f);
    colors[ImGuiCol_ChildBg] = ImVec4(0.082f, 0.106f, 0.148f, 0.94f);
    colors[ImGuiCol_PopupBg] = ImVec4(0.070f, 0.092f, 0.132f, 0.97f);
    colors[ImGuiCol_Border] = ImVec4(0.17f, 0.22f, 0.30f, 0.85f);
    colors[ImGuiCol_BorderShadow] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.11f, 0.14f, 0.20f, 1.00f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.15f, 0.20f, 0.28f, 1.00f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.18f, 0.25f, 0.35f, 1.00f);
    colors[ImGuiCol_TitleBg] = ImVec4(0.055f, 0.072f, 0.102f, 1.00f);
    colors[ImGuiCol_TitleBgActive] = ImVec4(0.075f, 0.098f, 0.140f, 1.00f);
    colors[ImGuiCol_Button] = ImVec4(0.12f, 0.16f, 0.23f, 1.00f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.13f, 0.74f, 0.86f, 0.32f);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.13f, 0.83f, 0.93f, 0.52f);
    colors[ImGuiCol_Header] = ImVec4(0.13f, 0.74f, 0.86f, 0.22f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.13f, 0.74f, 0.86f, 0.36f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.13f, 0.83f, 0.93f, 0.52f);
    colors[ImGuiCol_SliderGrab] = ImVec4(0.13f, 0.83f, 0.93f, 0.95f);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.06f, 0.82f, 0.56f, 1.00f);
    colors[ImGuiCol_CheckMark] = ImVec4(0.06f, 0.82f, 0.56f, 1.00f);
    colors[ImGuiCol_Tab] = ImVec4(0.09f, 0.12f, 0.17f, 1.00f);
    colors[ImGuiCol_TabHovered] = ImVec4(0.13f, 0.74f, 0.86f, 0.35f);
    colors[ImGuiCol_TabSelected] = ImVec4(0.13f, 0.83f, 0.93f, 0.28f);
    colors[ImGuiCol_PlotLines] = ImVec4(0.13f, 0.83f, 0.93f, 1.00f);
    colors[ImGuiCol_PlotHistogram] = ImVec4(0.06f, 0.82f, 0.56f, 1.00f);
    colors[ImGuiCol_Separator] = ImVec4(0.17f, 0.22f, 0.30f, 0.75f);
    colors[ImGuiCol_TableHeaderBg] = ImVec4(0.10f, 0.13f, 0.19f, 1.00f);
    colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.08f, 0.10f, 0.15f, 0.55f);

    if (scale > 0.5f && std::fabs(scale - 1.0f) > 0.05f) {
        style.ScaleAllSizes(scale);
    }
}

void draw_sparkline(ImDrawList* draw_list, const ImVec2& origin, const ImVec2& size,
                    std::span<const float> values, ImU32 line_color, ImU32 fill_bg) {
    draw_list->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), fill_bg, 8.0f);
    draw_list->AddRect(origin, ImVec2(origin.x + size.x, origin.y + size.y),
                       IM_COL32(44, 56, 76, 210), 8.0f);

    // Subtle horizontal guide lines.
    for (int g = 1; g <= 3; ++g) {
        const float gy = origin.y + size.y * (static_cast<float>(g) * 0.25f);
        draw_list->AddLine(ImVec2(origin.x + 6.0f, gy), ImVec2(origin.x + size.x - 6.0f, gy),
                           IM_COL32(42, 54, 72, 90), 1.0f);
    }

    const ui::SparklineSeries series = ui::normalize_sparkline(values);
    if (series.normalized_y.empty()) {
        return;
    }

    const float pad = 8.0f;
    const float w = std::max(1.0f, size.x - 2.0f * pad);
    const float h = std::max(1.0f, size.y - 2.0f * pad);
    const float bottom_y = origin.y + size.y - pad;
    const std::size_t n = series.normalized_y.size();

    if (n == 1) {
        const ImVec2 pt(origin.x + pad + w * 0.5f,
                        origin.y + pad + h * (1.0f - series.normalized_y[0]));
        draw_list->AddCircleFilled(pt, 4.0f, line_color);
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
        draw_list->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), line_color, 2.2f);
    }

    const ImVec2 last_pt(origin.x + pad + w,
                         origin.y + pad + (1.0f - series.normalized_y.back()) * h);
    draw_list->AddCircleFilled(last_pt, 3.5f, line_color);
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
                draw_list->AddLine(ImVec2(seg.a.x, seg.a.y), ImVec2(seg.b.x, seg.b.y), outline_col,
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
            return ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event*>(native_event));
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

        const float sidebar_w = std::round(248.0f * ui_scale_);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.043f, 0.056f, 0.082f, 0.98f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
        if (ImGui::BeginChild("##Sidebar", ImVec2(sidebar_w, 0.0f), ImGuiChildFlags_Borders)) {
            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            ImGui::Indent(16.0f * ui_scale_);

            push_font_safe(font_heading_);
            ImGui::TextColored(ImVec4(0.13f, 0.83f, 0.93f, 1.0f), "AIMTRAINER");
            pop_font_safe(font_heading_);
            ImGui::TextDisabled("VULKAN 1.3  |  RAW INPUT");
            ImGui::Dummy(ImVec2(0.0f, 14.0f));
            ImGui::Unindent(16.0f * ui_scale_);
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 10.0f));

            const auto nav_item = [&](const char* label, UiScreen screen) {
                const bool active = (active_screen == screen);
                const float inset = 12.0f * ui_scale_;
                ImGui::Indent(inset);
                const ImVec2 btn_pos = ImGui::GetCursorScreenPos();
                const ImVec2 btn_sz(sidebar_w - 2.0f * inset, std::round(40.0f * ui_scale_));
                ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.06f, 0.5f));
                ImGui::PushStyleColor(ImGuiCol_Button, active ? ImVec4(0.13f, 0.83f, 0.93f, 0.20f)
                                                              : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::PushStyleColor(ImGuiCol_Border, active ? ImVec4(0.13f, 0.83f, 0.93f, 0.45f)
                                                              : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                if (ImGui::Button(label, btn_sz)) {
                    emit_nav(out, screen);
                }
                ImGui::PopStyleColor(2);
                ImGui::PopStyleVar();
                if (active) {
                    ImGui::GetWindowDrawList()->AddRectFilled(
                        ImVec2(btn_pos.x, btn_pos.y + 7.0f),
                        ImVec2(btn_pos.x + 3.5f, btn_pos.y + btn_sz.y - 7.0f),
                        IM_COL32(34, 211, 238, 255), 2.0f);
                }
                ImGui::Unindent(inset);
            };

            nav_item("Dashboard", UiScreen::MainMenu);
            nav_item("Scenarios & Playlists", UiScreen::ScenarioBrowser);
            nav_item("Stats & Trends", UiScreen::StatsHistory);
            nav_item("Settings", UiScreen::Settings);

            if (state.live_metrics != nullptr && state.live_metrics->phase == RunPhase::Paused) {
                ImGui::Dummy(ImVec2(0.0f, 10.0f));
                const float inset = 12.0f * ui_scale_;
                ImGui::Indent(inset);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.06f, 0.72f, 0.56f, 0.34f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.06f, 0.85f, 0.62f, 0.55f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.06f, 0.85f, 0.62f, 0.85f));
                if (ImGui::Button("Resume Paused Drill",
                                  ImVec2(sidebar_w - 2.0f * inset, std::round(38.0f * ui_scale_)))) {
                    emit_simple(out, UiAction::Type::ResumeRun);
                }
                ImGui::PopStyleColor(3);
                ImGui::Unindent(inset);
            }

            // Pin active sensitivity summary & Quit at bottom of sidebar.
            const float footer_y = std::max(ImGui::GetCursorPosY() + 20.0f,
                                            ImGui::GetWindowHeight() - 138.0f * ui_scale_);
            ImGui::SetCursorPosY(footer_y);
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 6.0f));
            const float foot_inset = 14.0f * ui_scale_;
            ImGui::Indent(foot_inset);
            if (state.config != nullptr) {
                ImGui::TextDisabled("ACTIVE PROFILE");
                push_font_safe(font_mono_);
                ImGui::TextColored(ImVec4(0.86f, 0.92f, 0.98f, 1.0f), "%.1f cm/360  |  %.0f FOV",
                                   static_cast<double>(state.config->aim.cm_per_360),
                                   static_cast<double>(state.config->aim.fov_degrees));
                pop_font_safe(font_mono_);
            }
            ImGui::Dummy(ImVec2(0.0f, 6.0f));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.28f, 0.11f, 0.13f, 0.70f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.55f, 0.16f, 0.20f, 0.85f));
            if (ImGui::Button("Quit Desktop", ImVec2(sidebar_w - 2.0f * foot_inset,
                                                     std::round(34.0f * ui_scale_)))) {
                emit_simple(out, UiAction::Type::RequestQuit);
            }
            ImGui::PopStyleColor(2);
            ImGui::Unindent(foot_inset);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.072f, 0.102f, 0.86f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28.0f, 24.0f));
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
        const ImVec2 box_sz(txt_sz.x + 16.0f, txt_sz.y + 6.0f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y),
                          mode_accent_u32(mode, 0.16f), 5.0f);
        dl->AddRect(pos, ImVec2(pos.x + box_sz.x, pos.y + box_sz.y), mode_accent_u32(mode, 0.50f),
                    5.0f);
        ImGui::SetCursorScreenPos(ImVec2(pos.x + 8.0f, pos.y + 3.0f));
        ImGui::TextColored(col, "%.*s", static_cast<int>(lbl.size()), lbl.data());
        ImGui::SetCursorScreenPos(ImVec2(pos.x + box_sz.x + 8.0f, pos.y + 3.0f));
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
        ImGui::Dummy(ImVec2(0.0f, 8.0f));

        // Quick Arena & Weapon Loadout bar right on the Dashboard.
        if (state.config != nullptr) {
            AppConfig quick_cfg = *state.config;
            bool quick_changed = false;
            const float loadout_h = std::round(58.0f * ui_scale_);
            if (ImGui::BeginChild("##QuickLoadout", ImVec2(0.0f, loadout_h),
                                  ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar)) {
                const float item_h = ImGui::GetFrameHeight();
                const float top_pad = std::max(0.0f, (loadout_h - item_h) * 0.5f -
                                                         ImGui::GetStyle().WindowPadding.y);
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + top_pad);
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("ARENA");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(std::round(235.0f * ui_scale_));
                quick_changed |=
                    combo_named_option("##DashArena", kArenaOptions, quick_cfg.video.selected_arena);
                ImGui::SameLine(0.0f, 18.0f * ui_scale_);
                quick_changed |= ImGui::Checkbox("Show Weapon (V)", &quick_cfg.video.viewmodel_enabled);
                if (quick_cfg.video.viewmodel_enabled) {
                    ImGui::SameLine(0.0f, 14.0f * ui_scale_);
                    ImGui::SetNextItemWidth(std::round(215.0f * ui_scale_));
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
            ImGui::Dummy(ImVec2(0.0f, 8.0f * ui_scale_));
        }

        // Featured drills section header with quick link to the full catalog.
        push_font_safe(font_heading_);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Featured Drills");
        pop_font_safe(font_heading_);
        ImGui::SameLine();
        const float browse_btn_w = std::round(190.0f * ui_scale_);
        ImGui::SetCursorPosX(
            std::max(ImGui::GetCursorPosX(),
                     ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - browse_btn_w));
        char browse_lbl[48]{};
        std::snprintf(browse_lbl, sizeof(browse_lbl), "Browse All %zu Drills",
                      state.scenarios.size());
        if (ImGui::Button(browse_lbl, ImVec2(browse_btn_w, std::round(30.0f * ui_scale_)))) {
            emit_nav(out, UiScreen::ScenarioBrowser);
        }
        ImGui::Dummy(ImVec2(0.0f, 4.0f * ui_scale_));

        const float avail_w = ImGui::GetContentRegionAvail().x;
        const int cols = avail_w >= (860.0f * ui_scale_) ? 3 : 2;
        const float gap = std::round(14.0f * ui_scale_);
        const float card_w =
            (avail_w - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        const float card_h = std::round(226.0f * ui_scale_);
        const float btn_h = std::round(34.0f * ui_scale_);
        const float stats_h = std::round(22.0f * ui_scale_);
        const float footer_reserve = btn_h + stats_h + std::round(26.0f * ui_scale_);

        std::size_t idx = 0;
        for (const ScenarioDefinition& s : state.scenarios) {
            if (idx > 0 && (idx % static_cast<std::size_t>(cols)) != 0) {
                ImGui::SameLine(0.0f, gap);
            }
            ImGui::PushID(s.id.c_str());
            const ImVec2 card_pos = ImGui::GetCursorScreenPos();
            if (ImGui::BeginChild("##Card", ImVec2(card_w, card_h), ImGuiChildFlags_Borders,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                // Mode-colored top accent stripe.
                ImGui::GetWindowDrawList()->AddRectFilled(
                    ImVec2(card_pos.x + 1.0f, card_pos.y + 1.0f),
                    ImVec2(card_pos.x + card_w - 1.0f, card_pos.y + std::round(4.5f * ui_scale_)),
                    mode_accent_u32(s.mode, 0.92f), 4.0f);

                ImGui::Dummy(ImVec2(0.0f, 4.0f * ui_scale_));
                render_mode_badge(s.mode);
                push_font_safe(font_mono_);
                ImGui::TextDisabled("%.0fs", static_cast<double>(s.duration_seconds));
                pop_font_safe(font_mono_);
                ImGui::Dummy(ImVec2(0.0f, 4.0f * ui_scale_));

                push_font_safe(font_heading_);
                ImGui::TextUnformatted(s.name.c_str());
                pop_font_safe(font_heading_);

                // Clip description cleanly inside its own region so long wrapped copy can never
                // overlap the personal-best telemetry line or Launch button.
                const float desc_h =
                    std::max(ImGui::GetTextLineHeight() * 2.0f,
                             ImGui::GetContentRegionAvail().y - footer_reserve);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
                if (ImGui::BeginChild("##Desc", ImVec2(0.0f, desc_h), 0,
                                      ImGuiWindowFlags_NoScrollbar |
                                          ImGuiWindowFlags_NoScrollWithMouse |
                                          ImGuiWindowFlags_NoInputs)) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.68f, 0.74f, 0.83f, 1.0f));
                    ImGui::TextWrapped("%s", s.description.c_str());
                    ImGui::PopStyleColor();
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor();

                ImGui::SetCursorPosY(card_h - footer_reserve + std::round(6.0f * ui_scale_));
                if (state.stats_store != nullptr) {
                    const auto agg = state.stats_store->aggregate_for_scenario(s.id);
                    push_font_safe(font_mono_);
                    if (agg.total_runs > 0) {
                        ImGui::TextDisabled("PB %.0f  |  AVG %.0f  |  %u RUNS", agg.best_score,
                                            agg.average_score, agg.total_runs);
                    } else {
                        ImGui::TextDisabled("NO RUNS RECORDED YET");
                    }
                    pop_font_safe(font_mono_);
                }

                ImGui::SetCursorPosY(card_h - btn_h - std::round(12.0f * ui_scale_));
                const ImVec4 acc = mode_accent_color(s.mode);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(acc.x, acc.y, acc.z, 0.22f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(acc.x, acc.y, acc.z, 0.42f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(acc.x, acc.y, acc.z, 0.55f));
                if (ImGui::Button("Launch Drill", ImVec2(-1.0f, btn_h))) {
                    emit_simple(out, UiAction::Type::SelectScenario, s.id);
                }
                ImGui::PopStyleColor(3);
            }
            ImGui::EndChild();
            ImGui::PopID();
            ++idx;
            if (idx >= 9) {
                break;
            }
        }

        ImGui::Dummy(ImVec2(0.0f, 18.0f * ui_scale_));
        push_font_safe(font_heading_);
        ImGui::TextUnformatted("Starter Playlists");
        pop_font_safe(font_heading_);
        ImGui::Spacing();

        const float pl_row_h = std::round(76.0f * ui_scale_);
        const float pl_btn_w = std::round(160.0f * ui_scale_);
        const float pl_btn_h = std::round(36.0f * ui_scale_);
        for (const PlaylistDefinition& pl : state.playlists) {
            ImGui::PushID(pl.id.c_str());
            if (ImGui::BeginChild("##PlRow", ImVec2(0.0f, pl_row_h), ImGuiChildFlags_Borders,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                const float text_w =
                    std::max(120.0f, ImGui::GetContentRegionAvail().x - pl_btn_w - 18.0f * ui_scale_);
                ImGui::BeginGroup();
                push_font_safe(font_heading_);
                ImGui::TextUnformatted(pl.name.c_str());
                pop_font_safe(font_heading_);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
                ImGui::TextDisabled("%zu drill(s)  |  %s", pl.entries.size(),
                                    pl.description.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndGroup();

                ImGui::SameLine();
                ImGui::SetCursorPosX(
                    std::max(ImGui::GetCursorPosX(),
                             ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - pl_btn_w));
                ImGui::SetCursorPosY((pl_row_h - pl_btn_h) * 0.5f);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13f, 0.83f, 0.93f, 0.22f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.13f, 0.83f, 0.93f, 0.40f));
                if (ImGui::Button("Start Playlist", ImVec2(pl_btn_w, pl_btn_h))) {
                    emit_simple(out, UiAction::Type::StartPlaylist, pl.id);
                }
                ImGui::PopStyleColor(2);
            }
            ImGui::EndChild();
            ImGui::PopID();
        }
        ImGui::Dummy(ImVec2(0.0f, 16.0f * ui_scale_));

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
                ImGui::SetNextItemWidth(320.0f);
                ImGui::InputTextWithHint("##Search", "Search name, tag, or description...",
                                         search_buffer_.data(), search_buffer_.size());
                ImGui::SameLine();

                const auto mode_pill = [&](const char* label, std::optional<ScenarioMode> m) {
                    const bool selected = (mode_filter_ == m);
                    if (selected) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13f, 0.83f, 0.93f, 0.34f));
                    }
                    if (ImGui::Button(label)) {
                        mode_filter_ = m;
                    }
                    if (selected) {
                        ImGui::PopStyleColor();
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
                const ScenarioDefinition* selected_scenario = nullptr;

                if (ImGui::BeginChild("##ScenarioList", ImVec2(list_w, 0.0f),
                                      ImGuiChildFlags_Borders)) {
                    for (const ScenarioDefinition& s : state.scenarios) {
                        if (!ui::matches_scenario_filter(s, query, mode_filter_)) {
                            continue;
                        }
                        if (selected_scenario_id_.empty()) {
                            selected_scenario_id_ = s.id;
                        }
                        const bool is_sel = (selected_scenario_id_ == s.id);
                        if (is_sel) {
                            selected_scenario = &s;
                        }
                        ImGui::PushID(s.id.c_str());
                        const float row_h = std::round(38.0f * ui_scale_);
                        if (ImGui::Selectable("##row", is_sel, 0, ImVec2(0.0f, row_h))) {
                            selected_scenario_id_ = s.id;
                            selected_scenario = &s;
                        }
                        const ImVec2 row_min = ImGui::GetItemRectMin();
                        const ImVec2 row_max = ImGui::GetItemRectMax();
                        const float row_mid_y = (row_min.y + row_max.y) * 0.5f;
                        ImDrawList* dl = ImGui::GetWindowDrawList();

                        // Vector mode dot avoids non-ASCII glyphs unsupported by default font
                        // atlases and stays vertically centered inside the highlight box.
                        const float dot_radius = 4.5f * ui_scale_;
                        const float dot_cx = row_min.x + 12.0f * ui_scale_ + dot_radius;
                        dl->AddCircleFilled(ImVec2(dot_cx, row_mid_y), dot_radius,
                                            mode_accent_u32(s.mode, 1.0f), 16);

                        char dur_buf[24]{};
                        std::snprintf(dur_buf, sizeof(dur_buf), "%.0fs",
                                      static_cast<double>(s.duration_seconds));
                        ImFont* mono = font_mono_ != nullptr ? font_mono_ : ImGui::GetFont();
                        const float mono_sz = mono->FontSize;
                        const ImVec2 dur_sz = mono->CalcTextSizeA(
                            mono_sz, std::numeric_limits<float>::max(), 0.0f, dur_buf);
                        const float dur_x = row_max.x - 12.0f * ui_scale_ - dur_sz.x;
                        const float dur_y = row_mid_y - dur_sz.y * 0.5f;
                        dl->AddText(mono, mono_sz, ImVec2(dur_x, dur_y),
                                    ImGui::GetColorU32(ImGuiCol_TextDisabled), dur_buf);

                        ImFont* body = font_body_ != nullptr ? font_body_ : ImGui::GetFont();
                        const float body_sz = body->FontSize;
                        const float label_x = dot_cx + dot_radius + 10.0f * ui_scale_;
                        const float label_y = row_mid_y - body_sz * 0.5f;
                        const ImVec4 label_clip(label_x, row_min.y,
                                                std::max(label_x, dur_x - 8.0f * ui_scale_),
                                                row_max.y);
                        dl->AddText(body, body_sz, ImVec2(label_x, label_y),
                                    ImGui::GetColorU32(ImGuiCol_Text), s.name.c_str(), nullptr,
                                    0.0f, &label_clip);
                        ImGui::PopID();
                    }
                }
                ImGui::EndChild();

                ImGui::SameLine(0.0f, 14.0f);
                if (ImGui::BeginChild("##ScenarioDetail", ImVec2(0.0f, 0.0f),
                                      ImGuiChildFlags_Borders)) {
                    if (selected_scenario != nullptr) {
                        render_mode_badge(selected_scenario->mode);
                        push_font_safe(font_mono_);
                        ImGui::TextDisabled(
                            "DURATION %.0fs",
                            static_cast<double>(selected_scenario->duration_seconds));
                        pop_font_safe(font_mono_);
                        ImGui::Dummy(ImVec2(0.0f, 6.0f));

                        push_font_safe(font_title_);
                        ImGui::TextUnformatted(selected_scenario->name.c_str());
                        pop_font_safe(font_title_);
                        ImGui::TextWrapped("%s", selected_scenario->description.c_str());

                        if (!selected_scenario->tags.empty()) {
                            ImGui::Spacing();
                            for (const std::string& tag : selected_scenario->tags) {
                                ImGui::SmallButton(tag.c_str());
                                ImGui::SameLine();
                            }
                            ImGui::NewLine();
                        }

                        if (state.stats_store != nullptr) {
                            const auto agg =
                                state.stats_store->aggregate_for_scenario(selected_scenario->id);
                            ImGui::Spacing();
                            ImGui::Separator();
                            ImGui::Spacing();
                            push_font_safe(font_mono_);
                            ImGui::Text("RUNS %-4u   BEST %-8.1f   AVG %-8.1f", agg.total_runs,
                                        agg.best_score, agg.average_score);
                            ImGui::Text("BEST ACC %.1f%%   |   BEST TTK %.0f ms",
                                        static_cast<double>(agg.best_accuracy_percent),
                                        static_cast<double>(agg.best_ttk_ms));
                            pop_font_safe(font_mono_);
                        }

                        ImGui::Dummy(ImVec2(0.0f, 16.0f));
                        const ImVec4 acc = mode_accent_color(selected_scenario->mode);
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(acc.x, acc.y, acc.z, 0.28f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                              ImVec4(acc.x, acc.y, acc.z, 0.48f));
                        if (ImGui::Button("Play Scenario", ImVec2(220.0f, 44.0f))) {
                            emit_simple(out, UiAction::Type::SelectScenario, selected_scenario->id);
                        }
                        ImGui::PopStyleColor(2);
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
                            ImGui::BulletText("%s (x%u)", entry.scenario_id.c_str(),
                                              entry.play_count);
                        }
                        ImGui::Spacing();
                        if (ImGui::Button("Start Playlist",
                                          ImVec2(std::round(176.0f * ui_scale_),
                                                 std::round(36.0f * ui_scale_)))) {
                            emit_simple(out, UiAction::Type::StartPlaylist, pl.id);
                        }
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
        ImGui::SetNextWindowSize(ImVec2(480.0f, 260.0f));
        if (!ImGui::Begin("Playlist Progress", nullptr,
                          ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                              ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::End();
            return;
        }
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
            if (ImGui::Button("Start / Next Drill", ImVec2(200.0f, 40.0f))) {
                emit_simple(out, UiAction::Type::AdvancePlaylist);
            }
            ImGui::SameLine();
        }
        if (ImGui::Button("Back to Menu", ImVec2(140.0f, 40.0f))) {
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

        // Top-center glass telemetry pill with JetBrains Mono KPIs.
        if (state.live_metrics != nullptr) {
            const LiveMetrics& m = *state.live_metrics;
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + 18.0f),
                                    ImGuiCond_Always, ImVec2(0.5f, 0.0f));
            ImGui::SetNextWindowBgAlpha(0.78f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 10.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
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

                metric_col("TIME", timer.c_str(), ImVec4(0.13f, 0.83f, 0.93f, 1.0f));
                ImGui::SameLine(0.0f, 28.0f);
                metric_col("SCORE", score_buf, ImVec4(0.96f, 0.98f, 1.0f, 1.0f));
                ImGui::SameLine(0.0f, 28.0f);
                metric_col(m.mode == ScenarioMode::Tracking ? "ToT" : "ACC", acc_buf,
                           acc_val >= 85.0f ? ImVec4(0.06f, 0.85f, 0.58f, 1.0f)
                                            : ImVec4(0.86f, 0.92f, 0.98f, 1.0f));
                if (m.mode != ScenarioMode::Tracking) {
                    ImGui::SameLine(0.0f, 28.0f);
                    metric_col("KILLS", kills_buf, ImVec4(0.98f, 0.62f, 0.30f, 1.0f));
                }
            }
            ImGui::End();
            ImGui::PopStyleVar(2);

            // Center countdown badge during Countdown phase.
            if (m.phase == RunPhase::Countdown && m.countdown_remaining_s > 0.0f) {
                const int val = static_cast<int>(std::ceil(m.countdown_remaining_s));
                char buf[16]{};
                std::snprintf(buf, sizeof(buf), "%d", val);
                bg_draw->AddCircleFilled(ImVec2(center.x, center.y - 84.0f), 34.0f,
                                         IM_COL32(10, 14, 22, 185), 32);
                bg_draw->AddCircle(ImVec2(center.x, center.y - 84.0f), 34.0f,
                                   IM_COL32(34, 211, 238, 220), 32, 2.0f);

                ImGui::SetNextWindowPos(ImVec2(center.x, center.y - 84.0f), ImGuiCond_Always,
                                        ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowBgAlpha(0.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
                if (ImGui::Begin("##Countdown", nullptr, kHudFlags)) {
                    push_font_safe(font_title_);
                    ImGui::TextColored(ImVec4(0.13f, 0.83f, 0.93f, 1.0f), "%s", buf);
                    pop_font_safe(font_title_);
                }
                ImGui::End();
                ImGui::PopStyleVar();
            }

            // Optional magazine/reload indicator.
            if (m.magazine_capacity > 0u) {
                ImGui::SetNextWindowPos(
                    ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y - 42.0f),
                    ImGuiCond_Always, ImVec2(0.5f, 1.0f));
                ImGui::SetNextWindowBgAlpha(0.75f);
                if (ImGui::Begin("##AmmoPill", nullptr, kHudFlags)) {
                    push_font_safe(font_mono_);
                    if (m.reloading) {
                        ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.22f, 1.0f), "RELOADING...");
                    } else {
                        ImGui::Text("AMMO %u / %u", m.ammo_in_magazine, m.magazine_capacity);
                    }
                    pop_font_safe(font_mono_);
                }
                ImGui::End();
            }
        }

        // Top-right monospace performance telemetry pill.
        const bool show_fps = state.config == nullptr || state.config->video.show_fps_overlay;
        const bool show_graph = state.config != nullptr && state.config->video.show_frametime_graph;
        if (state.timing != nullptr && (show_fps || show_graph)) {
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 18.0f, vp->Pos.y + 18.0f),
                                    ImGuiCond_Always, ImVec2(1.0f, 0.0f));
            ImGui::SetNextWindowBgAlpha(0.72f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 8.0f));
            if (ImGui::Begin("##PerfBadge", nullptr, kHudFlags)) {
                push_font_safe(font_mono_);
                ImGui::TextColored(ImVec4(0.06f, 0.85f, 0.58f, 1.0f), "%.0f FPS",
                                   static_cast<double>(state.timing->fps_instant));
                ImGui::SameLine();
                ImGui::TextDisabled("|  %.2f ms", static_cast<double>(state.timing->frame_time_ms));
                pop_font_safe(font_mono_);
                if (show_graph && frame_history_.count() > 1) {
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    const ImVec2 sz(176.0f, 46.0f);
                    const auto samples = frame_history_.ordered_samples();
                    draw_sparkline(ImGui::GetWindowDrawList(), p, sz, samples,
                                   IM_COL32(34, 211, 238, 240), IM_COL32(12, 16, 24, 225));
                    ImGui::Dummy(sz);
                }
            }
            ImGui::End();
            ImGui::PopStyleVar();
        }

        // Subtle bottom-left control hints while in active HUD.
        if (state.screen == UiScreen::InGameHud) {
            ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + 18.0f, vp->Pos.y + vp->Size.y - 18.0f),
                                    ImGuiCond_Always, ImVec2(0.0f, 1.0f));
            ImGui::SetNextWindowBgAlpha(0.45f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 6.0f));
            if (ImGui::Begin("##HudHints", nullptr, kHudFlags)) {
                push_font_safe(font_mono_);
                ImGui::TextDisabled("ESC Pause  |  R Restart  |  V Weapon");
                pop_font_safe(font_mono_);
            }
            ImGui::End();
            ImGui::PopStyleVar();
        }
    }

    void render_pause_overlay(const UiFrameState& state, std::vector<UiAction>& out) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::GetBackgroundDrawList()->AddRectFilled(
            vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
            IM_COL32(6, 9, 15, 175));

        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(std::round(390.0f * ui_scale_), 0.0f),
                                            ImVec2(std::round(440.0f * ui_scale_),
                                                   vp->Size.y * 0.85f));
        if (!ImGui::Begin("Paused", nullptr,
                          ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse |
                              ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::End();
            return;
        }
        if (state.active_scenario != nullptr) {
            push_font_safe(font_heading_);
            ImGui::TextUnformatted(state.active_scenario->name.c_str());
            pop_font_safe(font_heading_);
            ImGui::Spacing();
        }
        const float btn_h = std::round(40.0f * ui_scale_);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13f, 0.83f, 0.93f, 0.30f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.13f, 0.83f, 0.93f, 0.50f));
        if (ImGui::Button("Resume  (Esc)", ImVec2(-1.0f, btn_h))) {
            emit_simple(out, UiAction::Type::ResumeRun);
        }
        ImGui::PopStyleColor(2);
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
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::GetBackgroundDrawList()->AddRectFilled(
            vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y),
            IM_COL32(6, 9, 15, 165));

        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(580.0f, 455.0f));
        if (!ImGui::Begin("Run Complete", nullptr,
                          ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                              ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::End();
            return;
        }

        if (state.post_run_summary != nullptr) {
            const RunSummary& r = *state.post_run_summary;
            render_mode_badge(r.mode);
            ImGui::NewLine();
            push_font_safe(font_title_);
            ImGui::TextUnformatted(r.scenario_name.c_str());
            pop_font_safe(font_title_);

            bool is_new_pb = false;
            std::vector<float> recent_scores;
            if (state.stats_store != nullptr) {
                const auto agg = state.stats_store->aggregate_for_scenario(r.scenario_id);
                is_new_pb = (agg.total_runs <= 1u) || (r.final_score >= agg.best_score - 1.0e-3);
                const auto runs = state.stats_store->query_runs(r.scenario_id, 25);
                recent_scores.reserve(runs.size());
                for (const RunSummary& prev : runs) {
                    recent_scores.push_back(static_cast<float>(prev.final_score));
                }
            }

            push_font_safe(font_mono_large_);
            ImGui::TextColored(ImVec4(0.13f, 0.83f, 0.93f, 1.0f), "SCORE  %.1f", r.final_score);
            pop_font_safe(font_mono_large_);
            if (is_new_pb) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.06f, 0.85f, 0.58f, 1.0f), "   NEW PERSONAL BEST!");
            }
            ImGui::Separator();
            ImGui::Spacing();

            push_font_safe(font_mono_);
            if (r.mode == ScenarioMode::Tracking) {
                ImGui::Text("Time on Target: %.1f%%",
                            static_cast<double>(r.time_on_target_percent));
            } else {
                ImGui::Text("Accuracy: %.1f%% (%u/%u)   |   Kills: %u   |   Avg TTK: %.0f ms",
                            static_cast<double>(r.accuracy_percent), r.shots_hit, r.shots_fired,
                            r.kills, static_cast<double>(r.average_ttk_ms));
            }
            ImGui::TextDisabled("cm/360: %.1f   |   FOV: %.1f deg",
                                static_cast<double>(r.cm_per_360),
                                static_cast<double>(r.fov_degrees));
            pop_font_safe(font_mono_);

            if (!recent_scores.empty()) {
                ImGui::Spacing();
                ImGui::TextDisabled("Recent Score Trend (%zu runs)", recent_scores.size());
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const ImVec2 sz(ImGui::GetContentRegionAvail().x, 112.0f);
                draw_sparkline(ImGui::GetWindowDrawList(), p, sz, recent_scores,
                               IM_COL32(16, 210, 145, 255), IM_COL32(12, 16, 24, 235));
                ImGui::Dummy(sz);
            }
        }

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.13f, 0.83f, 0.93f, 0.28f));
        if (ImGui::Button("Play Again", ImVec2(165.0f, 40.0f))) {
            emit_simple(out, UiAction::Type::RestartRun);
        }
        ImGui::PopStyleColor();
        if (state.playlist_state != nullptr && state.playlist_state->active) {
            ImGui::SameLine();
            if (ImGui::Button("Next in Playlist", ImVec2(170.0f, 40.0f))) {
                emit_simple(out, UiAction::Type::AdvancePlaylist);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Scenario Browser", ImVec2(170.0f, 40.0f))) {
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
        bool changed = false;
        if (ImGui::BeginTabBar("##SettingsTabs")) {
            if (ImGui::BeginTabItem("Aim & Sensitivity")) {
                ImGui::Spacing();
                ImGui::SetNextItemWidth(360.0f);
                changed |=
                    ImGui::SliderFloat("cm / 360", &cfg.aim.cm_per_360, 5.0f, 120.0f, "%.2f cm");
                ImGui::SetNextItemWidth(220.0f);
                changed |=
                    ImGui::InputFloat("Mouse DPI", &cfg.aim.mouse_dpi, 50.0f, 200.0f, "%.0f");
                cfg.aim.mouse_dpi = math::clamp(cfg.aim.mouse_dpi, 100.0f, 32000.0f);

                const float deg_per_cnt =
                    ui::degrees_per_mouse_count(cfg.aim.cm_per_360, cfg.aim.mouse_dpi);
                push_font_safe(font_mono_);
                ImGui::TextDisabled("%.5f deg/count   |   %.2f in/360",
                                    static_cast<double>(deg_per_cnt),
                                    static_cast<double>(cfg.aim.cm_per_360 / kCmPerInch));
                pop_font_safe(font_mono_);

                ImGui::Spacing();
                ImGui::SetNextItemWidth(360.0f);
                changed |= ImGui::SliderFloat("FOV", &cfg.aim.fov_degrees, 60.0f, 130.0f, "%.1f");
                int fov_mode_int = static_cast<int>(cfg.aim.fov_mode);
                const char* fov_modes[] = {"Horizontal (16:9)", "Vertical", "Horizontal (Native)"};
                ImGui::SetNextItemWidth(260.0f);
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
                ImGui::SetNextItemWidth(260.0f);
                if (ImGui::Combo("Style", &style_int, styles, 4)) {
                    cfg.crosshair.style = static_cast<CrosshairStyle>(style_int);
                    changed = true;
                }
                ImGui::SetNextItemWidth(320.0f);
                changed |= ImGui::SliderFloat("Size (px)", &cfg.crosshair.size_px, 1.0f, 24.0f);
                ImGui::SetNextItemWidth(320.0f);
                changed |=
                    ImGui::SliderFloat("Thickness (px)", &cfg.crosshair.thickness_px, 1.0f, 8.0f);
                ImGui::SetNextItemWidth(320.0f);
                changed |= ImGui::SliderFloat("Gap (px)", &cfg.crosshair.gap_px, 0.0f, 20.0f);
                ImGui::SetNextItemWidth(320.0f);
                changed |=
                    ImGui::SliderFloat("Outline (px)", &cfg.crosshair.outline_px, 0.0f, 4.0f);
                ImGui::SetNextItemWidth(320.0f);
                changed |= ImGui::ColorEdit4("Color", &cfg.crosshair.color.x);
                ImGui::SetNextItemWidth(320.0f);
                changed |= ImGui::ColorEdit4("Outline Color", &cfg.crosshair.outline_color.x);
                changed |= ImGui::Checkbox("Hitmarkers", &cfg.crosshair.hitmarker_enabled);

                ImGui::Spacing();
                ImGui::TextDisabled("Live Preview");
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const ImVec2 box_sz(210.0f, 130.0f);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(p, ImVec2(p.x + box_sz.x, p.y + box_sz.y),
                                  IM_COL32(22, 27, 36, 255), 10.0f);
                dl->AddRect(p, ImVec2(p.x + box_sz.x, p.y + box_sz.y), IM_COL32(54, 68, 92, 255),
                            10.0f);
                draw_crosshair_and_hitmarker(dl, {p.x + box_sz.x * 0.5f, p.y + box_sz.y * 0.5f},
                                             cfg.crosshair, 0.0f, false, false);
                ImGui::Dummy(box_sz);
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Video")) {
                ImGui::Spacing();
                int pm_int = static_cast<int>(cfg.video.present_mode);
                const char* pms[] = {"Immediate (Uncapped)", "Mailbox (Tear-Free)", "FIFO (VSync)"};
                ImGui::SetNextItemWidth(280.0f);
                if (ImGui::Combo("Present Mode", &pm_int, pms, 3)) {
                    cfg.video.present_mode = static_cast<PresentMode>(pm_int);
                    changed = true;
                }
                int max_fps = static_cast<int>(cfg.video.max_fps);
                ImGui::SetNextItemWidth(220.0f);
                if (ImGui::InputInt("Max FPS (0 = Uncapped)", &max_fps, 30, 120)) {
                    cfg.video.max_fps = static_cast<std::uint32_t>(std::max(0, max_fps));
                    changed = true;
                }
                changed |= ImGui::Checkbox("Borderless Fullscreen (F11)",
                                           &cfg.video.borderless_fullscreen);
                changed |= ImGui::Checkbox("Show FPS Overlay", &cfg.video.show_fps_overlay);
                changed |= ImGui::Checkbox("Show Frametime Graph", &cfg.video.show_frametime_graph);

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                ImGui::TextDisabled("Arena & Weapon Viewmodel");
                ImGui::SetNextItemWidth(280.0f);
                changed |= combo_named_option("Arena Map", kArenaOptions, cfg.video.selected_arena);
                changed |=
                    ImGui::Checkbox("Show Weapon Viewmodel (V)", &cfg.video.viewmodel_enabled);
                ImGui::SetNextItemWidth(280.0f);
                changed |=
                    combo_named_option("Weapon Model", kWeaponOptions, cfg.video.viewmodel_weapon);
                ImGui::SetNextItemWidth(320.0f);
                changed |= ImGui::SliderFloat("Viewmodel FOV", &cfg.video.viewmodel_fov_deg, 45.0f,
                                              90.0f, "%.0f deg");
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Audio")) {
                ImGui::Spacing();
                changed |= ImGui::Checkbox("Mute All Audio", &cfg.audio.muted);
                ImGui::SetNextItemWidth(340.0f);
                changed |=
                    ImGui::SliderFloat("Master Volume", &cfg.audio.master_volume, 0.0f, 1.0f);
                ImGui::SetNextItemWidth(340.0f);
                changed |= ImGui::SliderFloat("Hit Volume", &cfg.audio.hit_volume, 0.0f, 1.0f);
                ImGui::SetNextItemWidth(340.0f);
                changed |= ImGui::SliderFloat("Kill Volume", &cfg.audio.kill_volume, 0.0f, 1.0f);
                ImGui::SetNextItemWidth(340.0f);
                changed |= ImGui::SliderFloat("Miss Volume", &cfg.audio.miss_volume, 0.0f, 1.0f);
                ImGui::SetNextItemWidth(340.0f);
                changed |= ImGui::SliderFloat("UI Volume", &cfg.audio.ui_volume, 0.0f, 1.0f);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::Button("Apply Settings", ImVec2(190.0f, 40.0f)) || changed) {
            UiAction act;
            act.type = UiAction::Type::UpdateConfig;
            act.updated_config = cfg;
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

        if (stats_scenario_id_.empty() && !state.scenarios.empty()) {
            stats_scenario_id_ = state.scenarios[0].id;
        }

        ImGui::SetNextItemWidth(280.0f);
        if (ImGui::BeginCombo("Scenario", stats_scenario_id_.c_str())) {
            for (const ScenarioDefinition& s : state.scenarios) {
                const bool sel = (stats_scenario_id_ == s.id);
                if (ImGui::Selectable(s.name.c_str(), sel)) {
                    stats_scenario_id_ = s.id;
                }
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
        push_font_safe(font_mono_);
        ImGui::Text("RUNS %u   |   BEST %.1f   |   AVG %.1f   |   BEST ACC %.1f%%   |   BEST TTK "
                    "%.0f ms",
                    agg.total_runs, agg.best_score, agg.average_score,
                    static_cast<double>(agg.best_accuracy_percent),
                    static_cast<double>(agg.best_ttk_ms));
        pop_font_safe(font_mono_);

        const auto runs = state.stats_store->query_runs(stats_scenario_id_, 100);
        std::vector<float> scores;
        std::vector<float> accs;
        scores.reserve(runs.size());
        accs.reserve(runs.size());
        for (const RunSummary& r : runs) {
            scores.push_back(static_cast<float>(r.final_score));
            accs.push_back(r.accuracy_percent);
        }

        ImGui::Spacing();
        const float chart_w = std::max(240.0f, (ImGui::GetContentRegionAvail().x - 16.0f) * 0.5f);
        if (ImGui::BeginChild("##ScoreChart", ImVec2(chart_w, 168.0f), ImGuiChildFlags_Borders)) {
            ImGui::TextDisabled("Score Progression");
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 sz(ImGui::GetContentRegionAvail().x, 120.0f);
            draw_sparkline(ImGui::GetWindowDrawList(), p, sz, scores, IM_COL32(34, 211, 238, 255),
                           IM_COL32(12, 16, 24, 235));
            ImGui::Dummy(sz);
        }
        ImGui::EndChild();
        ImGui::SameLine(0.0f, 16.0f);
        if (ImGui::BeginChild("##AccChart", ImVec2(0.0f, 168.0f), ImGuiChildFlags_Borders)) {
            ImGui::TextDisabled("Accuracy / ToT %% Progression");
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 sz(ImGui::GetContentRegionAvail().x, 120.0f);
            draw_sparkline(ImGui::GetWindowDrawList(), p, sz, accs, IM_COL32(16, 210, 145, 255),
                           IM_COL32(12, 16, 24, 235));
            ImGui::Dummy(sz);
        }
        ImGui::EndChild();

        ImGui::Spacing();
        push_font_safe(font_heading_);
        ImGui::TextUnformatted("Recent Runs");
        pop_font_safe(font_heading_);
        if (ImGui::BeginTable("##RecentRunsTable", 5,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY,
                              ImVec2(0.0f, 0.0f))) {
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
                    ImGui::Text("%.1f%%", static_cast<double>(r.accuracy_percent));
                    pop_font_safe(font_mono_);
                }
                if (ImGui::TableNextColumn()) {
                    push_font_safe(font_mono_);
                    ImGui::Text("%u", r.kills);
                    pop_font_safe(font_mono_);
                }
                if (ImGui::TableNextColumn()) {
                    push_font_safe(font_mono_);
                    ImGui::Text("%.0f ms", static_cast<double>(r.average_ttk_ms));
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
        ImGui::SetNextWindowPos(
            ImVec2(vp->Pos.x + vp->Size.x - 18.0f, vp->Pos.y + vp->Size.y - 18.0f),
            ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.90f);
        constexpr ImGuiWindowFlags kToastFlags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::Begin("##Toasts", nullptr, kToastFlags)) {
            for (const std::string& msg : toasts) {
                ImGui::TextColored(ImVec4(0.13f, 0.83f, 0.93f, 1.0f), "%s", msg.c_str());
            }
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
