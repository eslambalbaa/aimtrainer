#pragma once

#include "vkforge/types.hpp"

#include <cstdint>
#include <memory>

namespace vkforge {

// Standalone, window-system-agnostic Vulkan 1.3+ PBR renderer.
// Features: Dynamic Rendering, Synchronization2, Volk, VMA, Infinite Reverse-Z depth,
// hardware mipmaps + anisotropic filtering, MSAA, two-pass viewmodel/overlay depth clearing,
// GPU timestamp profiling, and uncapped Immediate / Mailbox / FIFO presentation.
class Renderer : public NonCopyable {
public:
    virtual ~Renderer() = default;

    virtual Status initialize(SurfaceProvider surface_provider, const RendererConfig& config) = 0;
    virtual void shutdown() = 0;
    virtual void wait_idle() = 0;

    virtual Status on_resize(Extent2D new_extent) = 0;
    virtual Status set_present_mode(PresentMode mode) = 0;

    virtual Result<MeshHandle> upload_mesh(const MeshData& mesh) = 0;
    virtual void destroy_mesh(MeshHandle handle) = 0;

    virtual Result<TextureHandle> upload_texture(const TextureData& texture) = 0;
    virtual void destroy_texture(TextureHandle handle) = 0;

    // Invalid TextureHandle values automatically bind built-in 1x1 fallback textures
    // (white sRGB albedo, flat tangent-space normal, and unity metallic-roughness).
    virtual Result<MaterialHandle> create_material(const MaterialData& material,
                                                   TextureHandle albedo = {},
                                                   TextureHandle normal = {},
                                                   TextureHandle metallic_roughness = {}) = 0;
    virtual void destroy_material(MaterialHandle handle) = 0;

    [[nodiscard]] virtual OverlayVulkanContext overlay_vulkan_context() const = 0;
    [[nodiscard]] virtual std::uint64_t swapchain_generation() const = 0;
    virtual void set_overlay_callback(OverlayRecordCallback callback) = 0;

    virtual Status render_frame(const FrameDesc& frame) = 0;
    // Schedules a readback of the next rendered swapchain frame to a 24-bit BMP file.
    virtual void request_frame_capture(const std::filesystem::path& bmp_path) = 0;
    [[nodiscard]] virtual RendererStats stats() const = 0;
};

std::unique_ptr<Renderer> create_renderer();

} // namespace vkforge
