#include "core/i_platform.hpp"

#include "input_mapping.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace aim {

namespace {

struct SdlWindowDeleter {
    void operator()(SDL_Window* window) const noexcept {
        if (window != nullptr) {
            SDL_DestroyWindow(window);
        }
    }
};

using UniqueWindow = std::unique_ptr<SDL_Window, SdlWindowDeleter>;

void apply_raw_mouse_hints(bool raw_mouse_input) noexcept {
    // When enabled, disable OS pointer acceleration/scaling so relative deltas stay 1:1 with
    // hardware counts.
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, raw_mouse_input ? "0" : "1");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_MODE_CENTER, "1");
}

class PlatformSdl3 final : public IPlatform {
public:
    ~PlatformSdl3() override { shutdown(); }

    Status initialize(const WindowDesc& desc) override {
        shutdown();
        apply_raw_mouse_hints(raw_mouse_input_);

        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
            return Status::error(ErrorCode::PlatformError,
                                 std::string("SDL_Init failed: ") + SDL_GetError());
        }
        sdl_initialized_ = true;

        SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (desc.resizable) {
            flags |= SDL_WINDOW_RESIZABLE;
        }
        if (desc.borderless_fullscreen) {
            flags |= SDL_WINDOW_FULLSCREEN;
        }

        window_.reset(SDL_CreateWindow(desc.title.c_str(), static_cast<int>(desc.width),
                                       static_cast<int>(desc.height), flags));
        if (!window_) {
            const std::string err = SDL_GetError();
            shutdown();
            return Status::error(ErrorCode::PlatformError, "SDL_CreateWindow failed: " + err);
        }

        const SDL_WindowFlags current_flags = SDL_GetWindowFlags(window_.get());
        focused_ = (current_flags & SDL_WINDOW_INPUT_FOCUS) != 0;
        minimized_ = (current_flags & SDL_WINDOW_MINIMIZED) != 0;
        input_tracker_.reset();
        return Status::ok_status();
    }

    void shutdown() override {
        if (window_ != nullptr && relative_mouse_mode_) {
            SDL_SetWindowRelativeMouseMode(window_.get(), false);
        }
        relative_mouse_mode_ = false;
        focused_ = false;
        minimized_ = false;
        event_hook_ = nullptr;
        window_.reset();
        if (sdl_initialized_) {
            SDL_Quit();
            sdl_initialized_ = false;
        }
        input_tracker_.reset();
    }

    bool poll_events(InputSnapshot& out_input) override {
        input_tracker_.begin_frame();
        bool keep_running = true;

        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            const bool hook_consumed = event_hook_ ? event_hook_(&event) : false;

            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                keep_running = false;
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                focused_ = true;
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                focused_ = false;
                input_tracker_.on_focus_lost();
                break;
            case SDL_EVENT_WINDOW_MINIMIZED:
                minimized_ = true;
                break;
            case SDL_EVENT_WINDOW_RESTORED:
                minimized_ = false;
                break;
            case SDL_EVENT_KEY_DOWN: {
                focused_ = true;
                if (!hook_consumed && !event.key.repeat) {
                    Key mapped =
                        platform::map_sdl_scancode(static_cast<std::uint32_t>(event.key.scancode));
                    if (mapped == Key::Unknown) {
                        mapped = platform::map_sdl_keycode(event.key.key);
                    }
                    input_tracker_.on_key(mapped, true);
                }
                break;
            }
            case SDL_EVENT_KEY_UP: {
                Key mapped =
                    platform::map_sdl_scancode(static_cast<std::uint32_t>(event.key.scancode));
                if (mapped == Key::Unknown) {
                    mapped = platform::map_sdl_keycode(event.key.key);
                }
                input_tracker_.on_key(mapped, false);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                focused_ = true;
                if (!hook_consumed) {
                    input_tracker_.on_mouse_button(
                        platform::map_sdl_mouse_button(event.button.button), true);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                input_tracker_.on_mouse_button(platform::map_sdl_mouse_button(event.button.button),
                                               false);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (!hook_consumed) {
                    input_tracker_.on_mouse_motion(event.motion.xrel, event.motion.yrel,
                                                   event.motion.timestamp);
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (!hook_consumed) {
                    input_tracker_.on_mouse_wheel(event.wheel.y);
                }
                break;
            default:
                break;
            }
        }

        out_input = input_tracker_.snapshot();
        return keep_running;
    }

    Status set_relative_mouse_mode(bool enabled) override {
        if (!window_) {
            return Status::error(ErrorCode::PlatformError, "Window is not initialized");
        }
        apply_raw_mouse_hints(raw_mouse_input_);
        if (!SDL_SetWindowRelativeMouseMode(window_.get(), enabled)) {
            return Status::error(ErrorCode::PlatformError,
                                 std::string("SDL_SetWindowRelativeMouseMode failed: ") +
                                     SDL_GetError());
        }
        relative_mouse_mode_ = enabled;
        return Status::ok_status();
    }

    [[nodiscard]] bool is_relative_mouse_mode() const override { return relative_mouse_mode_; }

    void set_raw_mouse_input(bool enabled) override {
        raw_mouse_input_ = enabled;
        apply_raw_mouse_hints(raw_mouse_input_);
    }

    [[nodiscard]] Extent2D framebuffer_extent() const override {
        if (!window_) {
            return {};
        }
        int w = 0;
        int h = 0;
        SDL_GetWindowSizeInPixels(window_.get(), &w, &h);
        return {w > 0 ? static_cast<std::uint32_t>(w) : 0u,
                h > 0 ? static_cast<std::uint32_t>(h) : 0u};
    }

    [[nodiscard]] Extent2D window_extent() const override {
        if (!window_) {
            return {};
        }
        int w = 0;
        int h = 0;
        SDL_GetWindowSize(window_.get(), &w, &h);
        return {w > 0 ? static_cast<std::uint32_t>(w) : 0u,
                h > 0 ? static_cast<std::uint32_t>(h) : 0u};
    }

    [[nodiscard]] float display_scale() const override {
        if (!window_) {
            return 1.0f;
        }
        const float scale = SDL_GetWindowDisplayScale(window_.get());
        return scale > 0.0f ? scale : 1.0f;
    }

    [[nodiscard]] bool is_minimized() const override {
        if (!window_) {
            return false;
        }
        return minimized_ || (SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_MINIMIZED) != 0;
    }

    [[nodiscard]] bool is_focused() const override {
        if (!window_) {
            return false;
        }
        const SDL_WindowFlags flags = SDL_GetWindowFlags(window_.get());
        if ((flags & SDL_WINDOW_MINIMIZED) != 0) {
            return false;
        }
        return (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
    }

    void focus_window() override {
        if (window_) {
            SDL_RaiseWindow(window_.get());
            focused_ = (SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_INPUT_FOCUS) != 0;
        }
    }

    Status set_borderless_fullscreen(bool enabled) override {
        if (!window_) {
            return Status::error(ErrorCode::PlatformError, "Window is not initialized");
        }
        if (enabled && !SDL_SetWindowFullscreenMode(window_.get(), nullptr)) {
            return Status::error(ErrorCode::PlatformError,
                                 std::string("SDL_SetWindowFullscreenMode failed: ") +
                                     SDL_GetError());
        }
        if (!SDL_SetWindowFullscreen(window_.get(), enabled)) {
            return Status::error(ErrorCode::PlatformError,
                                 std::string("SDL_SetWindowFullscreen failed: ") + SDL_GetError());
        }
        return Status::ok_status();
    }

    [[nodiscard]] std::uint64_t now_ns() const override { return SDL_GetTicksNS(); }

    [[nodiscard]] std::vector<std::string> required_vulkan_instance_extensions() const override {
        std::vector<std::string> result;
        Uint32 count = 0;
        const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&count);
        if (extensions == nullptr || count == 0) {
            return result;
        }
        result.reserve(count);
        for (Uint32 i = 0; i < count; ++i) {
            result.emplace_back(extensions[i]);
        }
        return result;
    }

    Status create_vulkan_surface(void* vk_instance, void** out_vk_surface) const override {
        if (!window_) {
            return Status::error(ErrorCode::PlatformError, "Window is not initialized");
        }
        if (vk_instance == nullptr || out_vk_surface == nullptr) {
            return Status::error(ErrorCode::InvalidArgument,
                                 "vk_instance and out_vk_surface must be non-null");
        }
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (!SDL_Vulkan_CreateSurface(window_.get(), static_cast<VkInstance>(vk_instance), nullptr,
                                      &surface)) {
            return Status::error(ErrorCode::PlatformError,
                                 std::string("SDL_Vulkan_CreateSurface failed: ") + SDL_GetError());
        }
        *out_vk_surface = static_cast<void*>(surface);
        return Status::ok_status();
    }

    [[nodiscard]] void* native_window_handle() const override {
        return static_cast<void*>(window_.get());
    }

    void set_raw_event_hook(RawPlatformEventHook hook) override { event_hook_ = std::move(hook); }

private:
    bool sdl_initialized_ = false;
    bool relative_mouse_mode_ = false;
    bool raw_mouse_input_ = true;
    bool focused_ = false;
    bool minimized_ = false;
    UniqueWindow window_;
    platform::InputStateTracker input_tracker_;
    RawPlatformEventHook event_hook_;
};

} // namespace

std::unique_ptr<IPlatform> create_platform() {
    return std::make_unique<PlatformSdl3>();
}

} // namespace aim
