# vkforge

Standalone, window-system-agnostic **C++20 / Vulkan 1.3+** high-FPS PBR renderer library.

Drop `libs/vkforge` into any C++20 project (SDL3, GLFW, Win32, Wayland, X11) to get uncapped low-latency frames and clean physically based rendering with zero global SDK lock-in.

## Features

- **Modern Vulkan 1.3 Core:** Dynamic Rendering (`vkCmdBeginRendering`), `synchronization2`, `volk`, and Vulkan Memory Allocator (VMA).
- **High-Quality Visuals:** Cook-Torrance GGX PBR (albedo, tangent-space normal maps, metallic-roughness, emissive), automatic GPU mipmap chain generation (`vkCmdBlitImage`), up to 16x anisotropic filtering, MSAA (1x/2x/4x/8x), Infinite Reverse-Z depth, directional + up to 8 dynamic point lights, hemisphere ambient, configurable fog, and ACES Filmic tone mapping.
- **High-FPS Low-Latency Architecture:** Uncapped `Immediate` / tear-free `Mailbox` / `FIFO` presentation, frames-in-flight pipelining, redundant bind elimination, and hardware GPU timestamp + VRAM budget telemetry.
- **Two-Pass 3D Overlay / Viewmodel Support:** Optional depth-cleared second pass with independent projection matrix so first-person weapons or 3D gizmos never clip or distort at wide FOVs.
- **Zero Windowing Lock-In:** Connects to any windowing backend through `vkforge::SurfaceProvider` (4 lightweight callbacks) and exposes `OverlayVulkanContext` + `set_overlay_callback(...)` for Dear ImGui or custom 2D HUDs.

## Drop-In Integration (CMake)

```cmake
add_subdirectory(libs/vkforge)
target_link_libraries(my_app PRIVATE vkforge::vkforge)
```

`vkforge` automatically reuses existing `Vulkan::Headers`, `volk::volk`, and `GPUOpen::VulkanMemoryAllocator` targets if your project already provides them, or fetches pinned releases via `FetchContent` when used standalone.

## Quickstart

```cpp
#include <vkforge/vkforge.hpp>

auto renderer = vkforge::create_renderer();

vkforge::SurfaceProvider surface{
    .required_instance_extensions = [&] { return my_window.vk_extensions(); },
    .create_surface = [&](void* inst, void** out_surf) {
        return my_window.create_vk_surface(inst, out_surf)
            ? vkforge::Status::ok_status()
            : vkforge::Status::error(vkforge::ErrorCode::GraphicsError, "Surface failed");
    },
    .framebuffer_extent = [&] { return vkforge::Extent2D{w, h}; },
    .is_minimized = [&] { return my_window.is_minimized(); },
};

vkforge::RendererConfig cfg;
cfg.app_name = "MyFPS";
cfg.present_mode = vkforge::PresentMode::Immediate;
cfg.msaa_samples = 4;
cfg.max_anisotropy = 16.0f;
cfg.shader_dir = "shaders";

renderer->initialize(std::move(surface), cfg);

auto mesh = renderer->upload_mesh(my_mesh).value();
auto tex  = renderer->upload_texture(my_albedo_rgba8).value();
auto mat  = renderer->create_material(vkforge::MaterialData{}, tex).value();

vkforge::FrameDesc frame;
frame.view_proj = my_proj_times_view;
frame.camera_position = {cam.x, cam.y, cam.z};
frame.world_instances.push_back({.mesh = mesh, .material = mat});
renderer->render_frame(frame);
```
