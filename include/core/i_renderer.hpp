#pragma once

#include "core/app_config.hpp"
#include "core/i_assets.hpp"
#include "core/i_platform.hpp"
#include "core/result.hpp"
#include "core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aim {

struct RendererConfig {
    PresentMode present_mode = PresentMode::Immediate;
    std::uint32_t msaa_samples = 4;
    bool enable_validation_layers = true;
    std::uint32_t frames_in_flight = 2;
    std::filesystem::path shader_dir = "shaders";
};

struct DirectionalLight {
    math::vec3 direction{-0.35f, -0.85f, -0.40f};
    float intensity = 2.8f;
    math::vec3 color{1.0f, 0.98f, 0.95f};
};

struct PointLight {
    math::vec3 position{0.0f, 5.0f, 0.0f};
    float range = 24.0f;
    math::vec3 color{0.95f, 0.97f, 1.0f};
    float intensity = 12.0f;
};

struct EnvironmentLighting {
    DirectionalLight sun;
    math::vec3 sky_ambient{0.18f, 0.21f, 0.27f};
    math::vec3 ground_ambient{0.08f, 0.09f, 0.11f};
    math::vec4 clear_color{0.06f, 0.07f, 0.09f, 1.0f};
    float exposure = 1.0f;
    float fog_strength = 0.26f;
    std::vector<PointLight> point_lights;
};

struct RenderInstance {
    MeshHandle mesh;
    MaterialHandle material;
    math::mat4 model_matrix = math::mat4::identity();
    math::vec4 tint_color{1.0f, 1.0f, 1.0f, 1.0f};
    float hit_flash = 0.0f;
    float health_fraction = 1.0f;
    float rim_strength = 0.0f;
};

struct SceneFrame {
    CameraState camera;
    EnvironmentLighting lighting;
    std::vector<RenderInstance> opaque_instances;
    std::vector<RenderInstance> target_instances;
    std::vector<RenderInstance> viewmodel_instances;
    float viewmodel_fov_deg = 68.0f;
    bool enable_taa_jitter = false;
};

struct RendererStats {
    float gpu_frame_time_ms = 0.0f;
    float cpu_submit_time_ms = 0.0f;
    std::uint32_t draw_calls = 0;
    std::uint32_t triangles = 0;
    std::uint64_t vram_used_bytes = 0;
    std::uint64_t vram_budget_bytes = 0;
    std::string gpu_name;
    PresentMode active_present_mode = PresentMode::Immediate;
};

// Opaque Vulkan handles exported strictly for UI Dynamic Rendering backend initialization.
// All fields map directly to Vulkan 1.3 handles (cast inside src/ui/ only).
struct UiVulkanContext {
    void* instance = nullptr;
    void* physical_device = nullptr;
    void* device = nullptr;
    void* graphics_queue = nullptr;
    std::uint32_t graphics_queue_family = 0;
    std::uint32_t min_image_count = 2;
    std::uint32_t image_count = 2;
    std::uint32_t swapchain_vk_format = 0;
    std::uint32_t msaa_samples = 1;
};

// Invoked inside the final swapchain Dynamic Rendering pass to record overlay draw commands.
using UiRecordCallback = std::function<void(void* vk_command_buffer)>;

class IRenderer : public NonCopyable {
public:
    virtual ~IRenderer() = default;

    // Initializes Vulkan 1.3+ (volk, VMA, Dynamic Rendering, synchronization2, Reverse-Z depth).
    // Rasterizer pipelines rendering CCW meshes must use VK_FRONT_FACE_COUNTER_CLOCKWISE to match
    // Y-down Vulkan projection matrices in include/math/vk_math.hpp.
    virtual Status initialize(IPlatform& platform, const RendererConfig& config) = 0;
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
                                                   TextureHandle albedo, TextureHandle normal,
                                                   TextureHandle metallic_roughness) = 0;
    virtual void destroy_material(MaterialHandle handle) = 0;

    [[nodiscard]] virtual UiVulkanContext ui_vulkan_context() const = 0;
    // Monotonically incremented each time the swapchain is created or recreated.
    [[nodiscard]] virtual std::uint64_t swapchain_generation() const = 0;
    virtual void set_ui_record_callback(UiRecordCallback callback) = 0;

    virtual Status render_frame(const SceneFrame& frame) = 0;
    virtual void request_frame_capture(const std::filesystem::path& bmp_path) { (void)bmp_path; }
    [[nodiscard]] virtual RendererStats stats() const = 0;
};

std::unique_ptr<IRenderer> create_renderer();

} // namespace aim
