#include "core/i_platform.hpp"

#include "input_mapping.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// windows.h must precede dwmapi.h on MinGW/Windows SDK headers.
// clang-format off
#include <windows.h>
#include <dwmapi.h>
// clang-format on
#endif

#include <algorithm>
#include <array>
#include <cmath>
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

bool apply_win32_window_chrome(SDL_Window* window) noexcept {
#ifdef _WIN32
    constexpr int kAppIconResourceId = 101;
    void* raw_hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                            SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    if (raw_hwnd == nullptr) {
        return false;
    }
    auto hwnd = static_cast<HWND>(raw_hwnd);

#ifdef DWMWA_USE_IMMERSIVE_DARK_MODE
    const BOOL dark_mode = TRUE;
    (void)DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark_mode, sizeof(dark_mode));
#endif
#ifdef DWMWA_CAPTION_COLOR
    const COLORREF caption_color = RGB(11, 14, 21);
    (void)DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption_color, sizeof(caption_color));
#endif
#ifdef DWMWA_BORDER_COLOR
    const COLORREF border_color = RGB(43, 56, 77);
    (void)DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border_color, sizeof(border_color));
#endif

    const HINSTANCE hinst = GetModuleHandleW(nullptr);
    const HANDLE big_icon = LoadImageW(hinst, MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON,
                                       GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON),
                                       LR_DEFAULTCOLOR | LR_SHARED);
    const HANDLE small_icon = LoadImageW(
        hinst, MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED);
    bool icon_loaded = false;
    if (big_icon != nullptr) {
        (void)SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big_icon));
        icon_loaded = true;
    }
    if (small_icon != nullptr) {
        (void)SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small_icon));
        icon_loaded = true;
    }
    return icon_loaded;
#else
    (void)window;
    return false;
#endif
}

void apply_sdl_window_icon(SDL_Window* window, const std::string& icon_path) noexcept {
    if (window == nullptr || icon_path.empty()) {
        return;
    }
    SDL_Surface* icon_surface = SDL_LoadBMP(icon_path.c_str());
    if (icon_surface != nullptr) {
        (void)SDL_SetWindowIcon(window, icon_surface);
        SDL_DestroySurface(icon_surface);
    }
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
        if (desc.start_hidden) {
            flags |= SDL_WINDOW_HIDDEN;
        }

        const SDL_DisplayID primary_display = SDL_GetPrimaryDisplay();
        Extent2D initial_win = compute_fitted_window_size(primary_display, desc.width, desc.height);
        if (desc.window_mode != WindowMode::Windowed && primary_display != 0) {
            if (const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(primary_display);
                desktop != nullptr && desktop->w > 0 && desktop->h > 0) {
                initial_win = {static_cast<std::uint32_t>(desktop->w),
                               static_cast<std::uint32_t>(desktop->h)};
            }
        }

        window_.reset(SDL_CreateWindow(desc.title.c_str(), static_cast<int>(initial_win.width),
                                       static_cast<int>(initial_win.height), flags));
        if (!window_) {
            const std::string err = SDL_GetError();
            shutdown();
            return Status::error(ErrorCode::PlatformError, "SDL_CreateWindow failed: " + err);
        }

        if (!apply_win32_window_chrome(window_.get())) {
            apply_sdl_window_icon(window_.get(), desc.icon_path);
        }

        if (primary_display != 0) {
            SDL_SetWindowPosition(
                window_.get(), static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(primary_display)),
                static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(primary_display)));
        }

        const WindowMode target_mode = desc.window_mode;
        if (target_mode != WindowMode::Windowed) {
            Status fs_st = apply_display_settings(target_mode, desc.width, desc.height);
            if (!fs_st.ok()) {
                shutdown();
                return fs_st;
            }
        } else if (!desc.start_hidden) {
            SDL_SyncWindow(window_.get());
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

    [[nodiscard]] Extent2D native_display_extent() const override {
        const SDL_DisplayID display_id = active_display_id();
        if (display_id != 0) {
            if (const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display_id);
                desktop != nullptr && desktop->w > 0 && desktop->h > 0) {
                const double density = desktop->pixel_density > 0.0f
                                           ? static_cast<double>(desktop->pixel_density)
                                           : 1.0;
                return {
                    static_cast<std::uint32_t>(
                        std::lround(static_cast<double>(desktop->w) * density)),
                    static_cast<std::uint32_t>(
                        std::lround(static_cast<double>(desktop->h) * density)),
                };
            }
        }
        const Extent2D fb = framebuffer_extent();
        return fb.valid() ? fb : Extent2D{1920u, 1080u};
    }

    [[nodiscard]] std::vector<DisplayResolution> available_resolutions() const override {
        std::vector<DisplayResolution> out;
        const SDL_DisplayID display_id = active_display_id();
        const Extent2D native = native_display_extent();
        float desktop_hz = 60.0f;

        if (display_id != 0) {
            if (const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display_id);
                desktop != nullptr && desktop->refresh_rate > 0.0f) {
                desktop_hz = desktop->refresh_rate;
            }
        }

        auto upsert = [&](std::uint32_t w, std::uint32_t h, float hz) {
            if (w < 800u || h < 600u) {
                return;
            }
            for (DisplayResolution& existing : out) {
                if (existing.width == w && existing.height == h) {
                    existing.refresh_hz = std::max(existing.refresh_hz, hz);
                    if (w == native.width && h == native.height) {
                        existing.native = true;
                    }
                    return;
                }
            }
            DisplayResolution entry;
            entry.width = w;
            entry.height = h;
            entry.refresh_hz = hz;
            entry.native = (w == native.width && h == native.height);
            out.push_back(entry);
        };

        if (display_id != 0) {
            int mode_count = 0;
            SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display_id, &mode_count);
            if (modes != nullptr) {
                for (int i = 0; i < mode_count; ++i) {
                    const SDL_DisplayMode* m = modes[i];
                    if (m == nullptr || m->w <= 0 || m->h <= 0) {
                        continue;
                    }
                    const double density =
                        m->pixel_density > 0.0f ? static_cast<double>(m->pixel_density) : 1.0;
                    const auto pw = static_cast<std::uint32_t>(
                        std::lround(static_cast<double>(m->w) * density));
                    const auto ph = static_cast<std::uint32_t>(
                        std::lround(static_cast<double>(m->h) * density));
                    upsert(pw, ph, m->refresh_rate > 0.0f ? m->refresh_rate : desktop_hz);
                }
                SDL_free(static_cast<void*>(modes));
            }
        }

        upsert(native.width, native.height, desktop_hz);

        // Ensure common 16:9 / 16:10 / 21:9 windowed presets that fit the monitor are selectable.
        constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 8> kCommonPresets{{
            {3840u, 2160u},
            {2560u, 1440u},
            {2560u, 1080u},
            {1920u, 1200u},
            {1920u, 1080u},
            {1600u, 900u},
            {1366u, 768u},
            {1280u, 720u},
        }};
        for (const auto& [pw, ph] : kCommonPresets) {
            if (pw <= native.width && ph <= native.height) {
                upsert(pw, ph, desktop_hz);
            }
        }

        std::sort(
            out.begin(), out.end(), [](const DisplayResolution& a, const DisplayResolution& b) {
                const std::uint64_t area_a =
                    static_cast<std::uint64_t>(a.width) * static_cast<std::uint64_t>(a.height);
                const std::uint64_t area_b =
                    static_cast<std::uint64_t>(b.width) * static_cast<std::uint64_t>(b.height);
                if (area_a != area_b) {
                    return area_a > area_b;
                }
                if (a.width != b.width) {
                    return a.width > b.width;
                }
                return a.height > b.height;
            });
        return out;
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
        if (window_ && (SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_HIDDEN) == 0) {
            SDL_RaiseWindow(window_.get());
            focused_ = (SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_INPUT_FOCUS) != 0;
        }
    }

    void show_window() override {
        if (!window_) {
            return;
        }
        if ((SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_HIDDEN) != 0) {
            SDL_ShowWindow(window_.get());
            SDL_SyncWindow(window_.get());
        }
        SDL_RaiseWindow(window_.get());
        const SDL_WindowFlags current_flags = SDL_GetWindowFlags(window_.get());
        focused_ = (current_flags & SDL_WINDOW_INPUT_FOCUS) != 0;
        minimized_ = (current_flags & SDL_WINDOW_MINIMIZED) != 0;
    }

    Status set_borderless_fullscreen(bool enabled) override {
        return apply_display_settings(
            enabled ? WindowMode::BorderlessFullscreen : WindowMode::Windowed, 0u, 0u);
    }

    Status apply_display_settings(WindowMode mode, std::uint32_t width,
                                  std::uint32_t height) override {
        if (!window_) {
            return Status::error(ErrorCode::PlatformError, "Window is not initialized");
        }

        const SDL_DisplayID display_id = active_display_id();

        if (mode == WindowMode::BorderlessFullscreen) {
            if (!SDL_SetWindowFullscreenMode(window_.get(), nullptr)) {
                return Status::error(ErrorCode::PlatformError,
                                     std::string("SDL_SetWindowFullscreenMode failed: ") +
                                         SDL_GetError());
            }
            if (!SDL_SetWindowFullscreen(window_.get(), true)) {
                return Status::error(ErrorCode::PlatformError,
                                     std::string("SDL_SetWindowFullscreen failed: ") +
                                         SDL_GetError());
            }
            SDL_SyncWindow(window_.get());
            return Status::ok_status();
        }

        if (mode == WindowMode::ExclusiveFullscreen) {
            const Extent2D native = native_display_extent();
            const std::uint32_t req_w = (width > 0u && height > 0u) ? width : native.width;
            const std::uint32_t req_h = (width > 0u && height > 0u) ? height : native.height;

            double density = 1.0;
            if (display_id != 0) {
                if (const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display_id);
                    desktop != nullptr && desktop->pixel_density > 0.0f) {
                    density = static_cast<double>(desktop->pixel_density);
                }
            }
            const int query_w =
                std::max(640, static_cast<int>(std::lround(static_cast<double>(req_w) / density)));
            const int query_h =
                std::max(480, static_cast<int>(std::lround(static_cast<double>(req_h) / density)));

            SDL_DisplayMode closest{};
            const bool found = (display_id != 0) &&
                               SDL_GetClosestFullscreenDisplayMode(display_id, query_w, query_h,
                                                                   0.0f, true, &closest);

            if (!SDL_SetWindowFullscreenMode(window_.get(), found ? &closest : nullptr)) {
                return Status::error(ErrorCode::PlatformError,
                                     std::string("SDL_SetWindowFullscreenMode failed: ") +
                                         SDL_GetError());
            }
            if (!SDL_SetWindowFullscreen(window_.get(), true)) {
                return Status::error(ErrorCode::PlatformError,
                                     std::string("SDL_SetWindowFullscreen failed: ") +
                                         SDL_GetError());
            }
            SDL_SyncWindow(window_.get());
            return Status::ok_status();
        }

        // WindowMode::Windowed
        if ((SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_FULLSCREEN) != 0) {
            if (!SDL_SetWindowFullscreen(window_.get(), false)) {
                return Status::error(ErrorCode::PlatformError,
                                     std::string("SDL_SetWindowFullscreen(false) failed: ") +
                                         SDL_GetError());
            }
            SDL_SyncWindow(window_.get());
        }
        if ((SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_MAXIMIZED) != 0) {
            SDL_RestoreWindow(window_.get());
            SDL_SyncWindow(window_.get());
        }

        const Extent2D target = compute_fitted_window_size(display_id, width, height);
        SDL_SetWindowSize(window_.get(), static_cast<int>(target.width),
                          static_cast<int>(target.height));
        if (display_id != 0) {
            SDL_SetWindowPosition(window_.get(),
                                  static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(display_id)),
                                  static_cast<int>(SDL_WINDOWPOS_CENTERED_DISPLAY(display_id)));
        }
        SDL_SyncWindow(window_.get());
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
    [[nodiscard]] SDL_DisplayID active_display_id() const noexcept {
        if (window_) {
            if (const SDL_DisplayID id = SDL_GetDisplayForWindow(window_.get()); id != 0) {
                return id;
            }
        }
        return SDL_GetPrimaryDisplay();
    }

    [[nodiscard]] Extent2D compute_fitted_window_size(SDL_DisplayID display_id, std::uint32_t req_w,
                                                      std::uint32_t req_h) const noexcept {
        int max_w = 1920;
        int max_h = 1040;
        float density = 1.0f;

        if (display_id != 0) {
            if (const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display_id);
                desktop != nullptr && desktop->pixel_density > 0.0f) {
                density = desktop->pixel_density;
            }
            SDL_Rect usable{};
            if (SDL_GetDisplayUsableBounds(display_id, &usable) && usable.w >= 640 &&
                usable.h >= 480) {
                max_w = usable.w;
                // Reserve ~36px for the OS titlebar/frame so window edges stay reachable.
                max_h = std::max(480, usable.h - 36);
            }
        }

        if (req_w == 0u || req_h == 0u) {
            if (max_w >= 2000 && max_h >= 1120) {
                return {1920u, 1080u};
            }
            if (max_w >= 1660 && max_h >= 940) {
                return {1600u, 900u};
            }
            if (max_w >= 1340 && max_h >= 760) {
                return {1280u, 720u};
            }
            return {static_cast<std::uint32_t>(std::max(640, max_w - 40)),
                    static_cast<std::uint32_t>(std::max(480, max_h - 40))};
        }

        const int logical_w = static_cast<int>(
            std::lround(static_cast<double>(req_w) / static_cast<double>(density)));
        const int logical_h = static_cast<int>(
            std::lround(static_cast<double>(req_h) / static_cast<double>(density)));
        return {static_cast<std::uint32_t>(std::clamp(logical_w, 640, max_w)),
                static_cast<std::uint32_t>(std::clamp(logical_h, 480, max_h))};
    }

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
