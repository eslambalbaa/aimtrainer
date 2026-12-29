#include "core/i_renderer.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>
#include <vkforge/vkforge.hpp>

namespace aim {
namespace {

ErrorCode from_vkforge_error(vkforge::ErrorCode code) noexcept {
    switch (code) {
    case vkforge::ErrorCode::Ok:
        return ErrorCode::Ok;
    case vkforge::ErrorCode::InvalidArgument:
        return ErrorCode::InvalidArgument;
    case vkforge::ErrorCode::NotFound:
        return ErrorCode::NotFound;
    case vkforge::ErrorCode::IoError:
        return ErrorCode::IoError;
    case vkforge::ErrorCode::ValidationFailed:
        return ErrorCode::ValidationFailed;
    case vkforge::ErrorCode::GraphicsError:
        return ErrorCode::GraphicsError;
    case vkforge::ErrorCode::Unsupported:
        return ErrorCode::Unsupported;
    case vkforge::ErrorCode::OutOfMemory:
        return ErrorCode::OutOfMemory;
    case vkforge::ErrorCode::InternalError:
        return ErrorCode::InternalError;
    }
    return ErrorCode::InternalError;
}

vkforge::ErrorCode to_vkforge_error(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::Ok:
        return vkforge::ErrorCode::Ok;
    case ErrorCode::InvalidArgument:
        return vkforge::ErrorCode::InvalidArgument;
    case ErrorCode::NotFound:
        return vkforge::ErrorCode::NotFound;
    case ErrorCode::IoError:
        return vkforge::ErrorCode::IoError;
    case ErrorCode::ValidationFailed:
        return vkforge::ErrorCode::ValidationFailed;
    case ErrorCode::GraphicsError:
        return vkforge::ErrorCode::GraphicsError;
    case ErrorCode::Unsupported:
        return vkforge::ErrorCode::Unsupported;
    case ErrorCode::OutOfMemory:
        return vkforge::ErrorCode::OutOfMemory;
    default:
        return vkforge::ErrorCode::InternalError;
    }
}

Status from_vkforge_status(const vkforge::Status& st) {
    return st.ok() ? Status::ok_status()
                   : Status::error(from_vkforge_error(st.code()), st.message());
}

vkforge::PresentMode to_vkforge_present_mode(PresentMode mode) noexcept {
    switch (mode) {
    case PresentMode::Immediate:
        return vkforge::PresentMode::Immediate;
    case PresentMode::Mailbox:
        return vkforge::PresentMode::Mailbox;
    case PresentMode::Fifo:
        return vkforge::PresentMode::Fifo;
    }
    return vkforge::PresentMode::Immediate;
}

PresentMode from_vkforge_present_mode(vkforge::PresentMode mode) noexcept {
    switch (mode) {
    case vkforge::PresentMode::Immediate:
        return PresentMode::Immediate;
    case vkforge::PresentMode::Mailbox:
        return PresentMode::Mailbox;
    case vkforge::PresentMode::Fifo:
        return PresentMode::Fifo;
    }
    return PresentMode::Immediate;
}

vkforge::Float3 to_f3(const math::vec3& v) noexcept {
    return {v.x, v.y, v.z};
}

vkforge::Float4 to_f4(const math::vec4& v) noexcept {
    return {v.x, v.y, v.z, v.w};
}

vkforge::Mat4 to_mat4(const math::mat4& m) noexcept {
    vkforge::Mat4 out{};
    static_assert(sizeof(math::mat4) == sizeof(vkforge::Mat4));
    std::memcpy(out.data(), &m, sizeof(out));
    return out;
}

vkforge::DrawInstance to_draw_instance(const RenderInstance& inst, bool is_target) noexcept {
    vkforge::DrawInstance out;
    out.mesh = vkforge::MeshHandle{inst.mesh.value};
    out.material = vkforge::MaterialHandle{inst.material.value};
    out.model_matrix = to_mat4(inst.model_matrix);
    out.tint_color = to_f4(inst.tint_color);
    out.custom_params = {inst.hit_flash, inst.health_fraction, is_target ? 1.0f : 0.0f,
                         inst.rim_strength};
    return out;
}

// Thin aimtrainer adapter over the standalone, drop-in vkforge Vulkan 1.3 renderer library.
class AimRendererAdapter final : public IRenderer {
public:
    AimRendererAdapter() : backend_(vkforge::create_renderer()) {}
    ~AimRendererAdapter() override { shutdown(); }

    Status initialize(IPlatform& platform, const RendererConfig& config) override {
        platform_ = &platform;
        frame_counter_ = 0;

        vkforge::SurfaceProvider provider;
        provider.required_instance_extensions = [&platform] {
            return platform.required_vulkan_instance_extensions();
        };
        provider.create_surface = [&platform](void* vk_instance,
                                              void** out_surface) -> vkforge::Status {
            Status st = platform.create_vulkan_surface(vk_instance, out_surface);
            return st.ok() ? vkforge::Status::ok_status()
                           : vkforge::Status::error(to_vkforge_error(st.code()), st.message());
        };
        provider.framebuffer_extent = [&platform]() -> vkforge::Extent2D {
            const Extent2D ext = platform.framebuffer_extent();
            return {ext.width, ext.height};
        };
        provider.is_minimized = [&platform]() -> bool {
            return platform.is_minimized();
        };

        vkforge::RendererConfig vk_cfg;
        vk_cfg.app_name = "aimtrainer";
        vk_cfg.present_mode = to_vkforge_present_mode(config.present_mode);
        vk_cfg.msaa_samples = config.msaa_samples;
        vk_cfg.max_anisotropy = 16.0f;
        vk_cfg.enable_validation_layers = config.enable_validation_layers;
        vk_cfg.frames_in_flight = config.frames_in_flight;
        vk_cfg.max_materials = 1024;
        vk_cfg.shader_dir = config.shader_dir;

        return from_vkforge_status(backend_->initialize(std::move(provider), vk_cfg));
    }

    void shutdown() override {
        if (backend_) {
            backend_->shutdown();
        }
        reusable_vk_frame_.lighting.point_lights.clear();
        reusable_vk_frame_.world_instances.clear();
        reusable_vk_frame_.entity_instances.clear();
        reusable_vk_frame_.overlay_instances.clear();
        reusable_vk_frame_.has_overlay_view_proj = false;
        platform_ = nullptr;
    }

    void wait_idle() override {
        if (backend_) {
            backend_->wait_idle();
        }
    }

    Status on_resize(Extent2D new_extent) override {
        return from_vkforge_status(backend_->on_resize({new_extent.width, new_extent.height}));
    }

    Status set_present_mode(PresentMode mode) override {
        return from_vkforge_status(backend_->set_present_mode(to_vkforge_present_mode(mode)));
    }

    Result<MeshHandle> upload_mesh(const MeshData& mesh) override {
        vkforge::MeshData vk_mesh;
        vk_mesh.vertices.resize(mesh.vertices.size());
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            const VertexPbr& src = mesh.vertices[i];
            vkforge::Vertex& dst = vk_mesh.vertices[i];
            dst.position = {src.position.x, src.position.y, src.position.z};
            dst.normal = {src.normal.x, src.normal.y, src.normal.z};
            dst.tangent = {src.tangent[0], src.tangent[1], src.tangent[2], src.tangent[3]};
            dst.uv = {src.uv.x, src.uv.y};
        }
        vk_mesh.indices = mesh.indices;

        auto res = backend_->upload_mesh(vk_mesh);
        if (!res.ok()) {
            return Result<MeshHandle>(from_vkforge_error(res.error().code), res.error().message);
        }
        return MeshHandle{res.value().value};
    }

    void destroy_mesh(MeshHandle handle) override {
        backend_->destroy_mesh(vkforge::MeshHandle{handle.value});
    }

    Result<TextureHandle> upload_texture(const TextureData& texture) override {
        vkforge::TextureData vk_tex;
        vk_tex.width = texture.width;
        vk_tex.height = texture.height;
        vk_tex.srgb = texture.srgb;
        vk_tex.generate_mipmaps = true;
        vk_tex.rgba8_pixels = texture.pixels;

        auto res = backend_->upload_texture(vk_tex);
        if (!res.ok()) {
            return Result<TextureHandle>(from_vkforge_error(res.error().code), res.error().message);
        }
        return TextureHandle{res.value().value};
    }

    void destroy_texture(TextureHandle handle) override {
        backend_->destroy_texture(vkforge::TextureHandle{handle.value});
    }

    Result<MaterialHandle> create_material(const MaterialData& material, TextureHandle albedo,
                                           TextureHandle normal,
                                           TextureHandle metallic_roughness) override {
        vkforge::MaterialData vk_mat;
        vk_mat.base_color_factor = to_f4(material.base_color_factor);
        vk_mat.emissive_factor = to_f3(material.emissive_factor);
        vk_mat.metallic_factor = material.metallic_factor;
        vk_mat.roughness_factor = material.roughness_factor;
        vk_mat.procedural_grid = material.procedural_grid;
        vk_mat.double_sided = material.double_sided;

        auto res = backend_->create_material(vk_mat, vkforge::TextureHandle{albedo.value},
                                             vkforge::TextureHandle{normal.value},
                                             vkforge::TextureHandle{metallic_roughness.value});
        if (!res.ok()) {
            return Result<MaterialHandle>(from_vkforge_error(res.error().code),
                                          res.error().message);
        }
        return MaterialHandle{res.value().value};
    }

    void destroy_material(MaterialHandle handle) override {
        backend_->destroy_material(vkforge::MaterialHandle{handle.value});
    }

    [[nodiscard]] UiVulkanContext ui_vulkan_context() const override {
        const vkforge::OverlayVulkanContext src = backend_->overlay_vulkan_context();
        UiVulkanContext dst;
        dst.instance = src.instance;
        dst.physical_device = src.physical_device;
        dst.device = src.device;
        dst.graphics_queue = src.graphics_queue;
        dst.graphics_queue_family = src.graphics_queue_family;
        dst.min_image_count = src.min_image_count;
        dst.image_count = src.image_count;
        dst.swapchain_vk_format = src.swapchain_vk_format;
        dst.msaa_samples = src.msaa_samples;
        return dst;
    }

    [[nodiscard]] std::uint64_t swapchain_generation() const override {
        return backend_->swapchain_generation();
    }

    void set_ui_record_callback(UiRecordCallback callback) override {
        backend_->set_overlay_callback(std::move(callback));
    }

    Status render_frame(const SceneFrame& frame) override {
        vkforge::FrameDesc& vk_frame = reusable_vk_frame_;
        vk_frame.lighting.point_lights.clear();
        vk_frame.world_instances.clear();
        vk_frame.entity_instances.clear();
        vk_frame.overlay_instances.clear();
        vk_frame.has_overlay_view_proj = false;

        math::mat4 proj = frame.camera.proj_matrix_infinite_reverse_z();
        if (frame.enable_taa_jitter && platform_ != nullptr) {
            const Extent2D ext = platform_->framebuffer_extent();
            if (ext.valid()) {
                const math::vec2 jitter = math::taa_jitter_ndc(
                    static_cast<std::uint32_t>(frame_counter_), ext.width, ext.height);
                proj = math::apply_taa_jitter_vk(proj, jitter);
            }
        }
        const math::mat4 view = frame.camera.view_matrix();
        vk_frame.view_proj = to_mat4(proj * view);
        vk_frame.camera_position = to_f3(frame.camera.position);

        vk_frame.lighting.sun.direction = to_f3(frame.lighting.sun.direction);
        vk_frame.lighting.sun.intensity = frame.lighting.sun.intensity;
        vk_frame.lighting.sun.color = to_f3(frame.lighting.sun.color);
        vk_frame.lighting.sky_ambient = to_f3(frame.lighting.sky_ambient);
        vk_frame.lighting.ground_ambient = to_f3(frame.lighting.ground_ambient);
        vk_frame.lighting.clear_color = to_f4(frame.lighting.clear_color);
        vk_frame.lighting.exposure = frame.lighting.exposure;
        vk_frame.lighting.fog_strength = frame.lighting.fog_strength;
        vk_frame.lighting.point_lights.reserve(frame.lighting.point_lights.size());
        for (const PointLight& pl : frame.lighting.point_lights) {
            vk_frame.lighting.point_lights.push_back(vkforge::PointLight{
                to_f3(pl.position),
                pl.range,
                to_f3(pl.color),
                pl.intensity,
            });
        }

        vk_frame.world_instances.reserve(frame.opaque_instances.size());
        for (const RenderInstance& inst : frame.opaque_instances) {
            vk_frame.world_instances.push_back(to_draw_instance(inst, false));
        }

        vk_frame.entity_instances.reserve(frame.target_instances.size());
        for (const RenderInstance& inst : frame.target_instances) {
            vk_frame.entity_instances.push_back(to_draw_instance(inst, true));
        }

        if (!frame.viewmodel_instances.empty()) {
            vk_frame.overlay_instances.reserve(frame.viewmodel_instances.size());
            for (const RenderInstance& inst : frame.viewmodel_instances) {
                vk_frame.overlay_instances.push_back(to_draw_instance(inst, false));
            }
            // Dedicated viewmodel perspective prevents weapon stretching at wide gameplay FOVs.
            CameraState vm_cam = frame.camera;
            vm_cam.vertical_fov_rad =
                math::radians(math::clamp(frame.viewmodel_fov_deg, 40.0f, 90.0f));
            vm_cam.near_z = 0.02f;
            vk_frame.has_overlay_view_proj = true;
            vk_frame.overlay_view_proj = to_mat4(vm_cam.proj_matrix_infinite_reverse_z() * view);
        }

        ++frame_counter_;
        return from_vkforge_status(backend_->render_frame(vk_frame));
    }

    void request_frame_capture(const std::filesystem::path& bmp_path) override {
        if (backend_) {
            backend_->request_frame_capture(bmp_path);
        }
    }

    [[nodiscard]] RendererStats stats() const override {
        const vkforge::RendererStats src = backend_->stats();
        RendererStats dst;
        dst.gpu_frame_time_ms = src.gpu_frame_time_ms;
        dst.cpu_submit_time_ms = src.cpu_submit_time_ms;
        dst.draw_calls = src.draw_calls;
        dst.triangles = src.triangles;
        dst.vram_used_bytes = src.vram_used_bytes;
        dst.vram_budget_bytes = src.vram_budget_bytes;
        dst.gpu_name = src.gpu_name;
        dst.active_present_mode = from_vkforge_present_mode(src.active_present_mode);
        return dst;
    }

private:
    std::unique_ptr<vkforge::Renderer> backend_;
    IPlatform* platform_ = nullptr;
    std::uint64_t frame_counter_ = 0;
    vkforge::FrameDesc reusable_vk_frame_;
};

} // namespace

std::unique_ptr<IRenderer> create_renderer() {
    return std::make_unique<AimRendererAdapter>();
}

} // namespace aim
