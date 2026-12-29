#include "core/i_platform.hpp"

#include "input_mapping.hpp"

#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <chrono>
#include <thread>

namespace {

using namespace aim;
using namespace aim::platform;

} // namespace

TEST_CASE("SDL keycode and mouse button mapping covers contract enums") {
    CHECK(map_sdl_keycode(SDLK_ESCAPE) == Key::Escape);
    CHECK(map_sdl_keycode(SDLK_RETURN) == Key::Return);
    CHECK(map_sdl_keycode(SDLK_KP_ENTER) == Key::Return);
    CHECK(map_sdl_keycode(SDLK_SPACE) == Key::Space);
    CHECK(map_sdl_keycode(SDLK_TAB) == Key::Tab);
    CHECK(map_sdl_keycode(SDLK_BACKSPACE) == Key::Backspace);
    CHECK(map_sdl_keycode(SDLK_W) == Key::W);
    CHECK(map_sdl_keycode(SDLK_A) == Key::A);
    CHECK(map_sdl_keycode(SDLK_S) == Key::S);
    CHECK(map_sdl_keycode(SDLK_D) == Key::D);
    CHECK(map_sdl_keycode(SDLK_R) == Key::R);
    CHECK(map_sdl_keycode(SDLK_F1) == Key::F1);
    CHECK(map_sdl_keycode(SDLK_F2) == Key::F2);
    CHECK(map_sdl_keycode(SDLK_F3) == Key::F3);
    CHECK(map_sdl_keycode(SDLK_F5) == Key::F5);
    CHECK(map_sdl_keycode(SDLK_F11) == Key::F11);
    CHECK(map_sdl_keycode(SDLK_LSHIFT) == Key::LeftShift);
    CHECK(map_sdl_keycode(SDLK_LCTRL) == Key::LeftCtrl);
    CHECK(map_sdl_keycode(SDLK_LALT) == Key::LeftAlt);
    CHECK(map_sdl_keycode(SDLK_RALT) == Key::RightAlt);
    CHECK(map_sdl_keycode(SDLK_UP) == Key::Up);
    CHECK(map_sdl_keycode(SDLK_DOWN) == Key::Down);
    CHECK(map_sdl_keycode(SDLK_LEFT) == Key::Left);
    CHECK(map_sdl_keycode(SDLK_RIGHT) == Key::Right);
    CHECK(map_sdl_keycode(SDLK_Z) == Key::Unknown);

    CHECK(map_sdl_scancode(SDL_SCANCODE_R) == Key::R);
    CHECK(map_sdl_scancode(SDL_SCANCODE_V) == Key::V);
    CHECK(map_sdl_scancode(SDL_SCANCODE_W) == Key::W);
    CHECK(map_sdl_scancode(SDL_SCANCODE_ESCAPE) == Key::Escape);
    CHECK(map_sdl_scancode(SDL_SCANCODE_F11) == Key::F11);
    CHECK(map_sdl_scancode(SDL_SCANCODE_LALT) == Key::LeftAlt);
    CHECK(map_sdl_scancode(SDL_SCANCODE_RALT) == Key::RightAlt);
    CHECK(map_sdl_scancode(SDL_SCANCODE_Z) == Key::Unknown);

    CHECK(map_sdl_mouse_button(SDL_BUTTON_LEFT) == MouseButton::Left);
    CHECK(map_sdl_mouse_button(SDL_BUTTON_RIGHT) == MouseButton::Right);
    CHECK(map_sdl_mouse_button(SDL_BUTTON_MIDDLE) == MouseButton::Middle);
    CHECK(map_sdl_mouse_button(SDL_BUTTON_X1) == MouseButton::X1);
    CHECK(map_sdl_mouse_button(SDL_BUTTON_X2) == MouseButton::X2);
    CHECK(map_sdl_mouse_button(99u) == MouseButton::Count);
}

TEST_CASE("InputStateTracker tracks edge transitions and ignores unknown sentinels") {
    InputStateTracker tracker;
    tracker.reset();

    tracker.begin_frame();
    tracker.on_key(Key::W, true);
    tracker.on_key(Key::Unknown, true);
    tracker.on_mouse_button(MouseButton::Left, true);
    tracker.on_mouse_button(MouseButton::Count, true);

    CHECK(tracker.snapshot().is_key_down(Key::W));
    CHECK(tracker.snapshot().was_key_pressed(Key::W));
    CHECK(!tracker.snapshot().was_key_released(Key::W));
    CHECK(tracker.snapshot().is_mouse_down(MouseButton::Left));
    CHECK(tracker.snapshot().was_mouse_pressed(MouseButton::Left));

    // Holding key across next frame clears pressed edge while keeping down state.
    tracker.begin_frame();
    tracker.on_key(Key::W, true);
    CHECK(tracker.snapshot().is_key_down(Key::W));
    CHECK(!tracker.snapshot().was_key_pressed(Key::W));
    CHECK(!tracker.snapshot().was_key_released(Key::W));

    tracker.begin_frame();
    tracker.on_key(Key::W, false);
    tracker.on_mouse_button(MouseButton::Left, false);
    CHECK(!tracker.snapshot().is_key_down(Key::W));
    CHECK(!tracker.snapshot().was_key_pressed(Key::W));
    CHECK(tracker.snapshot().was_key_released(Key::W));
    CHECK(!tracker.snapshot().is_mouse_down(MouseButton::Left));
    CHECK(tracker.snapshot().was_mouse_released(MouseButton::Left));
}

TEST_CASE("InputStateTracker accumulates raw mouse samples and timestamps") {
    InputStateTracker tracker;
    tracker.reset();
    tracker.begin_frame();

    tracker.on_mouse_motion(3.5f, -1.25f, 1000u);
    tracker.on_mouse_motion(-1.0f, 4.0f, 2500u);
    tracker.on_mouse_motion(2.0f, 0.5f, 2000u);
    tracker.on_mouse_wheel(1.5f);
    tracker.on_mouse_wheel(-0.5f);

    const InputSnapshot& snap = tracker.snapshot();
    CHECK(math::approx_equal(snap.mouse_dx, 4.5f, 1.0e-5f));
    CHECK(math::approx_equal(snap.mouse_dy, 3.25f, 1.0e-5f));
    CHECK(math::approx_equal(snap.scroll_y, 1.0f, 1.0e-5f));
    CHECK(snap.latest_input_timestamp_ns == 2500u);
    REQUIRE(snap.mouse_samples.size() == 3u);
    CHECK(snap.mouse_samples[0].timestamp_ns == 1000u);
    CHECK(math::approx_equal(snap.mouse_samples[1].dy, 4.0f, 1.0e-5f));

    tracker.begin_frame();
    CHECK(tracker.snapshot().mouse_samples.empty());
    CHECK(math::approx_equal(tracker.snapshot().mouse_dx, 0.0f, 1.0e-5f));
    CHECK(math::approx_equal(tracker.snapshot().scroll_y, 0.0f, 1.0e-5f));
}

TEST_CASE("InputStateTracker clears held inputs on focus loss") {
    InputStateTracker tracker;
    tracker.reset();
    tracker.begin_frame();
    tracker.on_key(Key::A, true);
    tracker.on_key(Key::R, true);
    tracker.on_mouse_button(MouseButton::Left, true);

    tracker.begin_frame();
    tracker.on_focus_lost();

    const InputSnapshot& snap = tracker.snapshot();
    CHECK(!snap.is_key_down(Key::A));
    CHECK(!snap.is_key_down(Key::R));
    CHECK(snap.was_key_released(Key::A));
    CHECK(snap.was_key_released(Key::R));
    CHECK(!snap.is_mouse_down(MouseButton::Left));
    CHECK(snap.was_mouse_released(MouseButton::Left));
}

TEST_CASE("Platform now_ns progresses monotonically without requiring a window") {
    auto platform = create_platform();
    REQUIRE(platform != nullptr);

    const std::uint64_t t0 = platform->now_ns();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const std::uint64_t t1 = platform->now_ns();
    CHECK(t1 >= t0);
    CHECK(t1 > t0);

    CHECK(platform->native_window_handle() == nullptr);
    CHECK(!platform->is_relative_mouse_mode());
    CHECK(!platform->set_relative_mouse_mode(true).ok());
    void* surface = nullptr;
    CHECK(!platform->create_vulkan_surface(nullptr, &surface).ok());
}

TEST_CASE("Platform enumerates display resolutions and switches window modes") {
    auto platform = create_platform();
    REQUIRE(platform != nullptr);

    WindowDesc desc;
    desc.title = "aimtrainer_display_test";
    desc.width = 0u;
    desc.height = 0u;
    desc.window_mode = WindowMode::Windowed;
    desc.borderless_fullscreen = false;
    Status init_st = platform->initialize(desc);
    if (!init_st.ok()) {
        // Headless CI without display server: skip live window assertions cleanly.
        return;
    }

    const Extent2D native = platform->native_display_extent();
    CHECK(native.valid());

    const auto resolutions = platform->available_resolutions();
    REQUIRE(!resolutions.empty());
    bool found_native = false;
    for (const DisplayResolution& r : resolutions) {
        CHECK(r.width >= 800u);
        CHECK(r.height >= 600u);
        if (r.native) {
            found_native = true;
        }
    }
    CHECK(found_native);

    CHECK(platform->apply_display_settings(WindowMode::Windowed, 1280u, 720u).ok());
    CHECK(platform->framebuffer_extent().valid());
    CHECK(platform->apply_display_settings(WindowMode::BorderlessFullscreen, 0u, 0u).ok());
    CHECK(platform->framebuffer_extent().valid());
    CHECK(platform->apply_display_settings(WindowMode::Windowed, 1280u, 720u).ok());
    platform->shutdown();
}
