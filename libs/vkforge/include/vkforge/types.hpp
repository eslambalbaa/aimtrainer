#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vkforge {

enum class ErrorCode : std::uint8_t {
    Ok = 0,
    InvalidArgument,
    NotFound,
    IoError,
    ValidationFailed,
    GraphicsError,
    Unsupported,
    OutOfMemory,
    InternalError,
};

struct Error {
    ErrorCode code = ErrorCode::Ok;
    std::string message;
};

class Status {
public:
    Status() = default;

    static Status ok_status() { return Status{}; }

    static Status error(ErrorCode code, std::string message) {
        Status s;
        s.code_ = code;
        s.message_ = std::move(message);
        return s;
    }

    [[nodiscard]] bool ok() const noexcept { return code_ == ErrorCode::Ok; }
    [[nodiscard]] explicit operator bool() const noexcept { return ok(); }
    [[nodiscard]] ErrorCode code() const noexcept { return code_; }
    [[nodiscard]] const std::string& message() const noexcept { return message_; }

private:
    ErrorCode code_ = ErrorCode::Ok;
    std::string message_;
};

template <typename T> class Result {
public:
    Result(T value) : value_(std::move(value)) {}
    Result(Error error) : error_(std::move(error)) {}
    Result(ErrorCode code, std::string message) : error_(Error{code, std::move(message)}) {}

    [[nodiscard]] bool ok() const noexcept { return value_.has_value(); }
    [[nodiscard]] explicit operator bool() const noexcept { return ok(); }

    [[nodiscard]] T& value() & { return *value_; }
    [[nodiscard]] const T& value() const& { return *value_; }
    [[nodiscard]] T&& value() && { return std::move(*value_); }

    [[nodiscard]] const Error& error() const noexcept { return error_; }

private:
    std::optional<T> value_;
    Error error_{};
};

class NonCopyable {
protected:
    NonCopyable() = default;
    ~NonCopyable() = default;
    NonCopyable(const NonCopyable&) = delete;
    NonCopyable& operator=(const NonCopyable&) = delete;
};

using Float2 = std::array<float, 2>;
using Float3 = std::array<float, 3>;
using Float4 = std::array<float, 4>;
// Column-major 4x4 matrix (16 floats, directly matching GLSL mat4 / Vulkan conventions).
using Mat4 = std::array<float, 16>;

inline constexpr Mat4 identity_mat4() noexcept {
    return {
        1.0f, 0.0f, 0.0f, 0.0f, // col 0
        0.0f, 1.0f, 0.0f, 0.0f, // col 1
        0.0f, 0.0f, 1.0f, 0.0f, // col 2
        0.0f, 0.0f, 0.0f, 1.0f, // col 3
    };
}

struct Extent2D {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    [[nodiscard]] constexpr bool valid() const noexcept { return width > 0u && height > 0u; }
    [[nodiscard]] constexpr float aspect_ratio() const noexcept {
        return height > 0u ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
    }
    [[nodiscard]] constexpr bool operator==(const Extent2D&) const noexcept = default;
};

template <typename Tag> struct Handle {
    static constexpr std::uint32_t kInvalid = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t value = kInvalid;

    [[nodiscard]] constexpr bool valid() const noexcept { return value != kInvalid; }
    [[nodiscard]] constexpr bool operator==(const Handle&) const noexcept = default;
};

struct MeshTag {};
struct TextureTag {};
struct MaterialTag {};

using MeshHandle = Handle<MeshTag>;
using TextureHandle = Handle<TextureTag>;
using MaterialHandle = Handle<MaterialTag>;

enum class PresentMode : std::uint8_t {
    Immediate = 0,
    Mailbox,
    Fifo,
};

struct alignas(16) Vertex {
    Float3 position{0.0f, 0.0f, 0.0f};
    Float3 normal{0.0f, 1.0f, 0.0f};
    Float4 tangent{1.0f, 0.0f, 0.0f, 1.0f};
    Float2 uv{0.0f, 0.0f};
};

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

struct TextureData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool srgb = true;
    bool generate_mipmaps = true;
    std::vector<std::uint8_t> rgba8_pixels;
};

struct MaterialData {
    Float4 base_color_factor{1.0f, 1.0f, 1.0f, 1.0f};
    Float3 emissive_factor{0.0f, 0.0f, 0.0f};
    float metallic_factor = 0.0f;
    float roughness_factor = 0.55f;
    bool procedural_grid = false;
    bool double_sided = false;
};

struct DirectionalLight {
    Float3 direction{-0.35f, -0.85f, -0.40f};
    float intensity = 2.8f;
    Float3 color{1.0f, 0.98f, 0.95f};
};

struct PointLight {
    Float3 position{0.0f, 5.0f, 0.0f};
    float range = 24.0f;
    Float3 color{0.95f, 0.97f, 1.0f};
    float intensity = 12.0f;
};

struct EnvironmentLighting {
    DirectionalLight sun;
    Float3 sky_ambient{0.18f, 0.21f, 0.27f};
    Float3 ground_ambient{0.08f, 0.09f, 0.11f};
    Float4 clear_color{0.06f, 0.07f, 0.09f, 1.0f};
    float exposure = 1.0f;
    float fog_strength = 0.25f;
    std::vector<PointLight> point_lights;
};

struct DrawInstance {
    MeshHandle mesh;
    MaterialHandle material;
    Mat4 model_matrix = identity_mat4();
    Float4 tint_color{1.0f, 1.0f, 1.0f, 1.0f};
    // Generic per-instance shader payload (e.g., hit flash, health fraction, highlight flags).
    Float4 custom_params{0.0f, 1.0f, 0.0f, 0.0f};
};

struct FrameDesc {
    Mat4 view_proj = identity_mat4();
    Float3 camera_position{0.0f, 0.0f, 0.0f};
    EnvironmentLighting lighting;

    // Main world depth-tested geometry.
    std::vector<DrawInstance> world_instances;
    // Highlighted/dynamic entity instances (can use rim/flash custom_params).
    std::vector<DrawInstance> entity_instances;

    // Optional second depth-cleared pass (e.g. first-person weapon viewmodel or 3D gizmos).
    // When has_overlay_view_proj is true, overlay_view_proj overrides view_proj for this pass.
    std::vector<DrawInstance> overlay_instances;
    bool has_overlay_view_proj = false;
    Mat4 overlay_view_proj = identity_mat4();
};

struct RendererConfig {
    std::string app_name = "vkforge_app";
    PresentMode present_mode = PresentMode::Immediate;
    std::uint32_t msaa_samples = 4;
    float max_anisotropy = 16.0f;
    bool enable_validation_layers = true;
    std::uint32_t frames_in_flight = 2;
    std::uint32_t max_materials = 1024;
    std::filesystem::path shader_dir = "shaders";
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

// Windowing-agnostic bridge: plug in SDL3, GLFW, Win32, X11, or Wayland with 4 callbacks.
struct SurfaceProvider {
    std::function<std::vector<std::string>()> required_instance_extensions;
    std::function<Status(void* vk_instance, void** out_vk_surface)> create_surface;
    std::function<Extent2D()> framebuffer_extent;
    std::function<bool()> is_minimized;
};

// Opaque Vulkan 1.3 handles exported for UI/overlay backends (e.g. Dear ImGui Dynamic Rendering).
struct OverlayVulkanContext {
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

using OverlayRecordCallback = std::function<void(void* vk_command_buffer)>;

} // namespace vkforge
