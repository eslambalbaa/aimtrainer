#include "core/i_ui.hpp"

#include "ui_hud_views.hpp"
#include "ui_menu_views.hpp"
#include "ui_settings_view.hpp"
#include "ui_shell.hpp"
#include "ui_style.hpp"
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
#include <filesystem>
#include <iostream>
#include <memory>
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

ImGui_ImplVulkan_InitInfo make_vulkan_init_info(const UiVulkanContext& ctx,
                                                VkDescriptorPool descriptor_pool,
                                                VkFormat& color_format) noexcept {
    ImGui_ImplVulkan_InitInfo init_info{};
    init_info.ApiVersion = VK_API_VERSION_1_3;
    init_info.Instance = static_cast<VkInstance>(ctx.instance);
    init_info.PhysicalDevice = static_cast<VkPhysicalDevice>(ctx.physical_device);
    init_info.Device = static_cast<VkDevice>(ctx.device);
    init_info.QueueFamily = ctx.graphics_queue_family;
    init_info.Queue = static_cast<VkQueue>(ctx.graphics_queue);
    init_info.DescriptorPool = descriptor_pool;
    init_info.MinImageCount = std::max(2u, ctx.min_image_count);
    init_info.ImageCount = std::max(init_info.MinImageCount, ctx.image_count);
    init_info.MSAASamples = to_vk_sample_count(ctx.msaa_samples);
    init_info.UseDynamicRendering = true;
    init_info.PipelineRenderingCreateInfo.sType =
        VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
    init_info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    init_info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &color_format;
    return init_info;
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
        view_ctx_.ui_scale = scale;
        load_fonts(assets_dir, scale);
        ui::apply_modern_theme(scale);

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

        ImGui_ImplVulkan_InitInfo init_info =
            make_vulkan_init_info(ctx, descriptor_pool_.handle(), color_format_);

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
        view_ctx_.clear_fonts();
        view_ctx_.invalidate_stats_caches();
        platform_ = nullptr;
        renderer_ = nullptr;
        initialized_ = false;
    }

    void begin_frame() override {
        if (!initialized_ || !vulkan_backend_ready_) {
            return;
        }
        ImGui::SetCurrentContext(context_.get());
        if (platform_ != nullptr) {
            const float current_scale = std::clamp(platform_->display_scale(), 0.75f, 3.0f);
            if (std::fabs(current_scale - view_ctx_.ui_scale) > 0.05f) {
                view_ctx_.ui_scale = current_scale;
                ui::apply_modern_theme(view_ctx_.ui_scale);
            }
        }
        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
    }

    void build_frame(const UiFrameState& state, std::vector<UiAction>& out_actions) override {
        out_actions.clear();
        if (!initialized_ || !vulkan_backend_ready_) {
            return;
        }
        ImGui::SetCurrentContext(context_.get());

        if (state.timing != nullptr) {
            view_ctx_.push_frame_time(state.timing->frame_time_ms);
        }

        switch (state.screen) {
        case UiScreen::MainMenu:
            ui::render_main_menu(view_ctx_, state, out_actions);
            break;
        case UiScreen::ScenarioBrowser:
            ui::render_scenario_browser(view_ctx_, state, out_actions);
            break;
        case UiScreen::PlaylistRunner:
            ui::render_playlist_runner(view_ctx_, state, out_actions);
            break;
        case UiScreen::InGameHud:
            ui::render_in_game_hud(view_ctx_, state);
            break;
        case UiScreen::PauseOverlay:
            ui::render_in_game_hud(view_ctx_, state);
            ui::render_pause_overlay(view_ctx_, state, out_actions);
            break;
        case UiScreen::PostRunSummary:
            ui::render_post_run_summary(view_ctx_, state, out_actions);
            break;
        case UiScreen::Settings:
            ui::render_settings(view_ctx_, state, out_actions);
            break;
        case UiScreen::StatsHistory:
            ui::render_stats_history(view_ctx_, state, out_actions);
            break;
        }

        ui::render_toasts(view_ctx_, state.toast_messages);
    }

    void end_frame() override {
        if (!initialized_ || !vulkan_backend_ready_) {
            return;
        }
        ImGui::SetCurrentContext(context_.get());
        ImGui::Render();
    }

    void record_draw_commands(void* vk_command_buffer) override {
        if (!initialized_ || !vulkan_backend_ready_ || vk_command_buffer == nullptr) {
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

            ImGui_ImplVulkan_InitInfo init_info =
                make_vulkan_init_info(ctx, descriptor_pool_.handle(), color_format_);
            vulkan_backend_ready_ = ImGui_ImplVulkan_Init(&init_info);
            if (!vulkan_backend_ready_) {
                std::cerr << "[ui] ImGui_ImplVulkan_Init failed after swapchain format change\n";
            }
            return;
        }
        if (vulkan_backend_ready_) {
            ImGui_ImplVulkan_SetMinImageCount(std::max(2u, ctx.min_image_count));
        }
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
            view_ctx_.font_body =
                io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(16.0f * scale), &cfg);
            view_ctx_.font_heading =
                io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(22.0f * scale), &cfg);
            view_ctx_.font_title =
                io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(34.0f * scale), &cfg);
        } else {
            ImFontConfig def_cfg;
            def_cfg.SizePixels = std::round(15.0f * scale);
            view_ctx_.font_body = io.Fonts->AddFontDefault(&def_cfg);
            view_ctx_.font_heading = view_ctx_.font_body;
            view_ctx_.font_title = view_ctx_.font_body;
        }

        if (std::filesystem::is_regular_file(mono_font_path)) {
            const std::string p = mono_font_path.string();
            view_ctx_.font_mono =
                io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(15.0f * scale), &cfg);
            view_ctx_.font_mono_large =
                io.Fonts->AddFontFromFileTTF(p.c_str(), std::round(24.0f * scale), &cfg);
        } else {
            view_ctx_.font_mono = view_ctx_.font_body;
            view_ctx_.font_mono_large = view_ctx_.font_heading;
        }
    }

    bool initialized_ = false;
    bool sdl_backend_ready_ = false;
    bool vulkan_backend_ready_ = false;
    IPlatform* platform_ = nullptr;
    IRenderer* renderer_ = nullptr;
    VkFormat color_format_ = VK_FORMAT_B8G8R8A8_SRGB;
    ui::ScopedDescriptorPool descriptor_pool_;
    ScopedImGuiContext context_;
    ui::UiViewContext view_ctx_;
};

} // namespace

std::unique_ptr<IUi> create_ui() {
    return std::make_unique<ImGuiUi>();
}

} // namespace aim
