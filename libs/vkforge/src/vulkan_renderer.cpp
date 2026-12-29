#include "gpu_types.hpp"
#include "vk_raii.hpp"
#include "vkforge/renderer.hpp"

#include <vk_mem_alloc.h>
#include <volk.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vkforge {
namespace {

using detail::DrawPushConstants;
using detail::GpuBuffer;
using detail::GpuFrameUniforms;
using detail::GpuImage;
using detail::GpuMaterialUniforms;
using detail::ScopedShaderModule;

bool has_extension(const std::vector<VkExtensionProperties>& exts, const char* name) noexcept {
    return std::any_of(exts.begin(), exts.end(), [name](const VkExtensionProperties& e) {
        return std::strcmp(e.extensionName, name) == 0;
    });
}

bool has_layer(const std::vector<VkLayerProperties>& layers, const char* name) noexcept {
    return std::any_of(layers.begin(), layers.end(), [name](const VkLayerProperties& l) {
        return std::strcmp(l.layerName, name) == 0;
    });
}

void cmd_image_barrier2(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect,
                        VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                        VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access,
                        VkImageLayout old_layout, VkImageLayout new_layout,
                        std::uint32_t base_mip = 0, std::uint32_t mip_count = 1) noexcept {
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcStageMask = src_stage;
    barrier.srcAccessMask = src_access;
    barrier.dstStageMask = dst_stage;
    barrier.dstAccessMask = dst_access;
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.baseMipLevel = base_mip;
    barrier.subresourceRange.levelCount = mip_count;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;

    VkDependencyInfo dep{};
    dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
}

struct GpuMesh {
    GpuBuffer vertex_buffer;
    GpuBuffer index_buffer;
    std::uint32_t index_count = 0;
    bool alive = false;
};

struct GpuTexture {
    GpuImage image;
    bool alive = false;
};

struct GpuMaterial {
    GpuBuffer uniform_buffer;
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    bool double_sided = false;
    bool alive = false;
};

struct FrameSync {
    VkCommandPool command_pool = VK_NULL_HANDLE;
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
    VkSemaphore image_available = VK_NULL_HANDLE;
    VkFence in_flight = VK_NULL_HANDLE;
    GpuBuffer frame_ubo;
    VkDescriptorSet frame_set = VK_NULL_HANDLE;
    GpuBuffer overlay_ubo;
    VkDescriptorSet overlay_set = VK_NULL_HANDLE;
    bool timestamp_written = false;
};

class VulkanRenderer final : public Renderer {
public:
    ~VulkanRenderer() override { shutdown(); }

    Status initialize(SurfaceProvider surface_provider, const RendererConfig& config) override {
        if (initialized_) {
            return Status::ok_status();
        }
        if (!surface_provider.required_instance_extensions || !surface_provider.create_surface ||
            !surface_provider.framebuffer_extent) {
            return Status::error(
                ErrorCode::InvalidArgument,
                "SurfaceProvider must supply extension, surface, and extent callbacks");
        }

        surface_provider_ = std::move(surface_provider);
        config_ = config;
        config_.frames_in_flight = std::clamp(config_.frames_in_flight, 1u, 3u);
        config_.max_materials = std::clamp(config_.max_materials, 64u, 8192u);

        if (volkInitialize() != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "volkInitialize failed: Vulkan loader unavailable");
        }

        if (Status st = create_instance(); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = create_surface(); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = pick_physical_device(); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = create_device_and_allocator(); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = create_upload_context(); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = create_descriptors_and_defaults(); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = create_swapchain(surface_provider_.framebuffer_extent()); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = create_frame_resources(); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = create_pbr_pipeline(); !st.ok()) {
            shutdown();
            return st;
        }

        initialized_ = true;
        return Status::ok_status();
    }

    void shutdown() override {
        if (device_ != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device_);
        }

        overlay_callback_ = nullptr;

        if (pbr_pipeline_doublesided_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, pbr_pipeline_doublesided_, nullptr);
            pbr_pipeline_doublesided_ = VK_NULL_HANDLE;
        }
        if (pbr_pipeline_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, pbr_pipeline_, nullptr);
            pbr_pipeline_ = VK_NULL_HANDLE;
        }
        if (pipeline_layout_ != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
            pipeline_layout_ = VK_NULL_HANDLE;
        }

        destroy_frame_resources();
        destroy_swapchain();

        materials_.clear();
        textures_.clear();
        meshes_.clear();
        free_material_slots_.clear();
        free_texture_slots_.clear();
        free_mesh_slots_.clear();
        default_albedo_.reset();
        default_normal_.reset();
        default_mr_.reset();
        default_material_ = MaterialHandle{};

        if (default_sampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(device_, default_sampler_, nullptr);
            default_sampler_ = VK_NULL_HANDLE;
        }
        if (descriptor_pool_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device_, descriptor_pool_, nullptr);
            descriptor_pool_ = VK_NULL_HANDLE;
        }
        if (material_set_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device_, material_set_layout_, nullptr);
            material_set_layout_ = VK_NULL_HANDLE;
        }
        if (frame_set_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device_, frame_set_layout_, nullptr);
            frame_set_layout_ = VK_NULL_HANDLE;
        }
        if (timestamp_pool_ != VK_NULL_HANDLE) {
            vkDestroyQueryPool(device_, timestamp_pool_, nullptr);
            timestamp_pool_ = VK_NULL_HANDLE;
        }
        if (upload_fence_ != VK_NULL_HANDLE) {
            vkDestroyFence(device_, upload_fence_, nullptr);
            upload_fence_ = VK_NULL_HANDLE;
        }
        if (upload_pool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, upload_pool_, nullptr);
            upload_pool_ = VK_NULL_HANDLE;
        }
        if (allocator_ != VK_NULL_HANDLE) {
            vmaDestroyAllocator(allocator_);
            allocator_ = VK_NULL_HANDLE;
        }
        if (device_ != VK_NULL_HANDLE) {
            vkDestroyDevice(device_, nullptr);
            device_ = VK_NULL_HANDLE;
        }
        if (surface_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_, surface_, nullptr);
            surface_ = VK_NULL_HANDLE;
        }
        if (instance_ != VK_NULL_HANDLE) {
            vkDestroyInstance(instance_, nullptr);
            instance_ = VK_NULL_HANDLE;
        }

        physical_device_ = VK_NULL_HANDLE;
        graphics_queue_ = VK_NULL_HANDLE;
        surface_provider_ = {};
        initialized_ = false;
    }

    void wait_idle() override {
        if (device_ != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device_);
        }
    }

    Status on_resize(Extent2D new_extent) override {
        if (!initialized_ || !new_extent.valid()) {
            return Status::ok_status();
        }
        return recreate_swapchain(new_extent);
    }

    Status set_present_mode(PresentMode mode) override {
        config_.present_mode = mode;
        if (!initialized_) {
            return Status::ok_status();
        }
        const Extent2D ext{swapchain_extent_.width, swapchain_extent_.height};
        return ext.valid() ? recreate_swapchain(ext) : Status::ok_status();
    }

    Result<MeshHandle> upload_mesh(const MeshData& mesh) override {
        if (!initialized_) {
            return Result<MeshHandle>(ErrorCode::GraphicsError, "Renderer not initialized");
        }
        if (mesh.vertices.empty() || mesh.indices.empty()) {
            return Result<MeshHandle>(ErrorCode::InvalidArgument,
                                      "Mesh must contain non-empty vertices and indices");
        }

        const VkDeviceSize vb_size =
            static_cast<VkDeviceSize>(mesh.vertices.size()) * sizeof(Vertex);
        const VkDeviceSize ib_size =
            static_cast<VkDeviceSize>(mesh.indices.size()) * sizeof(std::uint32_t);

        auto vb = create_device_buffer_from_data(mesh.vertices.data(), vb_size,
                                                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        if (!vb.ok()) {
            return Result<MeshHandle>(vb.error());
        }
        auto ib = create_device_buffer_from_data(mesh.indices.data(), ib_size,
                                                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        if (!ib.ok()) {
            return Result<MeshHandle>(ib.error());
        }

        GpuMesh gpu_mesh;
        gpu_mesh.vertex_buffer = std::move(vb).value();
        gpu_mesh.index_buffer = std::move(ib).value();
        gpu_mesh.index_count = static_cast<std::uint32_t>(mesh.indices.size());
        gpu_mesh.alive = true;

        std::uint32_t handle_idx = 0;
        if (!free_mesh_slots_.empty()) {
            handle_idx = free_mesh_slots_.back();
            free_mesh_slots_.pop_back();
            meshes_[handle_idx] = std::move(gpu_mesh);
        } else {
            handle_idx = static_cast<std::uint32_t>(meshes_.size());
            meshes_.push_back(std::move(gpu_mesh));
        }
        return MeshHandle{handle_idx};
    }

    void destroy_mesh(MeshHandle handle) override {
        if (!handle.valid() || handle.value >= meshes_.size() || !meshes_[handle.value].alive) {
            return;
        }
        wait_idle();
        meshes_[handle.value].vertex_buffer.reset();
        meshes_[handle.value].index_buffer.reset();
        meshes_[handle.value].index_count = 0;
        meshes_[handle.value].alive = false;
        free_mesh_slots_.push_back(handle.value);
    }

    Result<TextureHandle> upload_texture(const TextureData& texture) override {
        if (!initialized_) {
            return Result<TextureHandle>(ErrorCode::GraphicsError, "Renderer not initialized");
        }
        if (texture.width == 0u || texture.height == 0u || texture.rgba8_pixels.empty()) {
            return Result<TextureHandle>(ErrorCode::InvalidArgument, "Invalid texture dimensions");
        }
        const std::uint64_t pixel_count =
            static_cast<std::uint64_t>(texture.width) * static_cast<std::uint64_t>(texture.height);
        if (pixel_count > (static_cast<std::uint64_t>(SIZE_MAX) / 4ull)) {
            return Result<TextureHandle>(ErrorCode::InvalidArgument,
                                         "Texture dimensions overflow RGBA8 byte size");
        }
        const std::size_t expected_bytes = static_cast<std::size_t>(pixel_count * 4ull);
        if (texture.rgba8_pixels.size() < expected_bytes) {
            return Result<TextureHandle>(ErrorCode::InvalidArgument,
                                         "Texture pixel buffer smaller than width * height * 4");
        }
        const VkFormat fmt = texture.srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
        auto img = upload_rgba8_image(texture.width, texture.height, texture.rgba8_pixels.data(),
                                      expected_bytes, fmt, texture.generate_mipmaps);
        if (!img.ok()) {
            return Result<TextureHandle>(img.error());
        }

        GpuTexture gpu_tex;
        gpu_tex.image = std::move(img).value();
        gpu_tex.alive = true;

        std::uint32_t idx = 0;
        if (!free_texture_slots_.empty()) {
            idx = free_texture_slots_.back();
            free_texture_slots_.pop_back();
            textures_[idx] = std::move(gpu_tex);
        } else {
            idx = static_cast<std::uint32_t>(textures_.size());
            textures_.push_back(std::move(gpu_tex));
        }
        return TextureHandle{idx};
    }

    void destroy_texture(TextureHandle handle) override {
        if (!handle.valid() || handle.value >= textures_.size() || !textures_[handle.value].alive) {
            return;
        }
        wait_idle();
        textures_[handle.value].image.reset();
        textures_[handle.value].alive = false;
        free_texture_slots_.push_back(handle.value);
    }

    Result<MaterialHandle> create_material(const MaterialData& material, TextureHandle albedo,
                                           TextureHandle normal,
                                           TextureHandle metallic_roughness) override {
        if (!initialized_) {
            return Result<MaterialHandle>(ErrorCode::GraphicsError, "Renderer not initialized");
        }

        GpuMaterialUniforms ubo{};
        ubo.base_color_factor = material.base_color_factor;
        ubo.emissive_metallic = {material.emissive_factor[0], material.emissive_factor[1],
                                 material.emissive_factor[2], material.metallic_factor};
        const bool has_normal =
            normal.valid() && normal.value < textures_.size() && textures_[normal.value].alive;
        ubo.roughness_flags = {material.roughness_factor, material.procedural_grid ? 1.0f : 0.0f,
                               has_normal ? 1.0f : 0.0f, 0.0f};

        auto ubo_buf = create_host_visible_buffer(sizeof(GpuMaterialUniforms),
                                                  VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        if (!ubo_buf.ok()) {
            return Result<MaterialHandle>(ubo_buf.error());
        }
        std::memcpy(ubo_buf.value().mapped(), &ubo, sizeof(ubo));

        VkDescriptorSetAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc_info.descriptorPool = descriptor_pool_;
        alloc_info.descriptorSetCount = 1;
        alloc_info.pSetLayouts = &material_set_layout_;

        VkDescriptorSet set = VK_NULL_HANDLE;
        if (vkAllocateDescriptorSets(device_, &alloc_info, &set) != VK_SUCCESS) {
            return Result<MaterialHandle>(ErrorCode::OutOfMemory,
                                          "Material descriptor pool exhausted");
        }

        const auto resolve_view = [&](TextureHandle h, const GpuImage& fallback) noexcept {
            if (h.valid() && h.value < textures_.size() && textures_[h.value].alive) {
                return textures_[h.value].image.view();
            }
            return fallback.view();
        };

        VkDescriptorBufferInfo buf_info{};
        buf_info.buffer = ubo_buf.value().handle();
        buf_info.offset = 0;
        buf_info.range = sizeof(GpuMaterialUniforms);

        const std::array<VkDescriptorImageInfo, 3> img_infos{{
            {default_sampler_, resolve_view(albedo, default_albedo_),
             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {default_sampler_, resolve_view(normal, default_normal_),
             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {default_sampler_, resolve_view(metallic_roughness, default_mr_),
             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        }};

        std::array<VkWriteDescriptorSet, 4> writes{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = set;
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &buf_info;

        for (std::uint32_t i = 0; i < 3; ++i) {
            writes[i + 1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i + 1].dstSet = set;
            writes[i + 1].dstBinding = i + 1;
            writes[i + 1].descriptorCount = 1;
            writes[i + 1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i + 1].pImageInfo = &img_infos[i];
        }
        vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
                               nullptr);

        GpuMaterial mat;
        mat.uniform_buffer = std::move(ubo_buf).value();
        mat.descriptor_set = set;
        mat.double_sided = material.double_sided;
        mat.alive = true;

        std::uint32_t idx = 0;
        if (!free_material_slots_.empty()) {
            idx = free_material_slots_.back();
            free_material_slots_.pop_back();
            materials_[idx] = std::move(mat);
        } else {
            idx = static_cast<std::uint32_t>(materials_.size());
            materials_.push_back(std::move(mat));
        }
        return MaterialHandle{idx};
    }

    void destroy_material(MaterialHandle handle) override {
        if (!handle.valid() || handle.value >= materials_.size() ||
            !materials_[handle.value].alive) {
            return;
        }
        wait_idle();
        if (materials_[handle.value].descriptor_set != VK_NULL_HANDLE) {
            vkFreeDescriptorSets(device_, descriptor_pool_, 1,
                                 &materials_[handle.value].descriptor_set);
            materials_[handle.value].descriptor_set = VK_NULL_HANDLE;
        }
        materials_[handle.value].uniform_buffer.reset();
        materials_[handle.value].double_sided = false;
        materials_[handle.value].alive = false;
        free_material_slots_.push_back(handle.value);
    }

    [[nodiscard]] OverlayVulkanContext overlay_vulkan_context() const override {
        OverlayVulkanContext ctx;
        ctx.instance = instance_;
        ctx.physical_device = physical_device_;
        ctx.device = device_;
        ctx.graphics_queue = graphics_queue_;
        ctx.graphics_queue_family = graphics_queue_family_;
        ctx.min_image_count = swapchain_min_image_count_;
        ctx.image_count = static_cast<std::uint32_t>(swapchain_images_.size());
        ctx.swapchain_vk_format = static_cast<std::uint32_t>(swapchain_format_);
        ctx.msaa_samples = 1;
        return ctx;
    }

    [[nodiscard]] std::uint64_t swapchain_generation() const override {
        return swapchain_generation_;
    }

    void set_overlay_callback(OverlayRecordCallback callback) override {
        overlay_callback_ = std::move(callback);
    }

    Status render_frame(const FrameDesc& frame) override {
        if (!initialized_) {
            return Status::error(ErrorCode::GraphicsError, "Renderer not initialized");
        }
        if (surface_provider_.is_minimized && surface_provider_.is_minimized()) {
            return Status::ok_status();
        }
        if (swapchain_ == VK_NULL_HANDLE || swapchain_extent_.width == 0u ||
            swapchain_extent_.height == 0u) {
            if (surface_provider_.framebuffer_extent) {
                const Extent2D ext = surface_provider_.framebuffer_extent();
                if (ext.valid()) {
                    Status rec_st = recreate_swapchain(ext);
                    if (!rec_st.ok()) {
                        return rec_st;
                    }
                }
            }
            if (swapchain_ == VK_NULL_HANDLE || swapchain_extent_.width == 0u ||
                swapchain_extent_.height == 0u) {
                return Status::ok_status();
            }
        }

        const auto cpu_start = std::chrono::steady_clock::now();
        FrameSync& fs = frames_[current_frame_];

        if (vkWaitForFences(device_, 1, &fs.in_flight, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkWaitForFences failed");
        }
        read_gpu_timestamps(current_frame_);

        std::uint32_t img_idx = 0;
        const VkResult acquire_res = vkAcquireNextImageKHR(
            device_, swapchain_, UINT64_MAX, fs.image_available, VK_NULL_HANDLE, &img_idx);
        if (acquire_res == VK_ERROR_OUT_OF_DATE_KHR) {
            if (surface_provider_.framebuffer_extent) {
                return recreate_swapchain(surface_provider_.framebuffer_extent());
            }
            return Status::ok_status();
        }
        if (acquire_res != VK_SUCCESS && acquire_res != VK_SUBOPTIMAL_KHR) {
            return Status::error(ErrorCode::GraphicsError, "vkAcquireNextImageKHR failed");
        }
        if (img_idx >= swapchain_images_.size() || img_idx >= swapchain_views_.size() ||
            img_idx >= image_render_finished_.size()) {
            return Status::error(ErrorCode::GraphicsError, "Acquired swapchain index out of range");
        }

        if (vkResetCommandPool(device_, fs.command_pool, 0) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkResetCommandPool failed");
        }

        update_frame_uniforms(fs, frame);

        VkCommandBuffer cmd = fs.command_buffer;
        VkCommandBufferBeginInfo begin_info{};
        begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(cmd, &begin_info) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkBeginCommandBuffer failed");
        }

        if (timestamp_pool_ != VK_NULL_HANDLE) {
            const std::uint32_t q_base = current_frame_ * 2u;
            vkCmdResetQueryPool(cmd, timestamp_pool_, q_base, 2);
            vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, timestamp_pool_, q_base);
            fs.timestamp_written = true;
        }

        cmd_image_barrier2(cmd, swapchain_images_[img_idx], VK_IMAGE_ASPECT_COLOR_BIT,
                           VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                           VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        if (msaa_samples_ > VK_SAMPLE_COUNT_1_BIT && msaa_color_.valid()) {
            cmd_image_barrier2(cmd, msaa_color_.handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        cmd_image_barrier2(cmd, depth_image_.handle(), VK_IMAGE_ASPECT_DEPTH_BIT,
                           VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                               VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                           0,
                           VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                               VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                           VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                           VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

        std::uint32_t draw_calls = 0;
        std::uint32_t triangles = 0;
        const bool has_overlay_3d = !frame.overlay_instances.empty();

        // Pass 1: Main 3D PBR Scene (Reverse-Z depth clear = 0.0f).
        begin_scene_rendering(cmd, swapchain_views_[img_idx], frame.lighting.clear_color, true,
                              !has_overlay_3d);
        bind_pbr_state(cmd, fs.frame_set);
        record_instance_list(cmd, frame.world_instances, draw_calls, triangles);
        record_instance_list(cmd, frame.entity_instances, draw_calls, triangles);
        vkCmdEndRendering(cmd);

        // Pass 2: Optional depth-cleared 3D overlay / weapon viewmodel pass.
        if (has_overlay_3d) {
            const VkImage color_target =
                (msaa_samples_ > VK_SAMPLE_COUNT_1_BIT && msaa_color_.valid())
                    ? msaa_color_.handle()
                    : swapchain_images_[img_idx];
            cmd_image_barrier2(
                cmd, color_target, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            cmd_image_barrier2(cmd, depth_image_.handle(), VK_IMAGE_ASPECT_DEPTH_BIT,
                               VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                   VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                               VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                   VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                               VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                               VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

            begin_scene_rendering(cmd, swapchain_views_[img_idx], frame.lighting.clear_color, false,
                                  true);
            const VkDescriptorSet ov_set =
                frame.has_overlay_view_proj ? fs.overlay_set : fs.frame_set;
            bind_pbr_state(cmd, ov_set);
            record_instance_list(cmd, frame.overlay_instances, draw_calls, triangles);
            vkCmdEndRendering(cmd);
        }

        // Pass 3: 1x UI Overlay on resolved swapchain image.
        if (overlay_callback_) {
            cmd_image_barrier2(
                cmd, swapchain_images_[img_idx], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

            VkRenderingAttachmentInfo ui_color{};
            ui_color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            ui_color.imageView = swapchain_views_[img_idx];
            ui_color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            ui_color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            ui_color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

            VkRenderingInfo ui_ri{};
            ui_ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            ui_ri.renderArea = {{0, 0}, swapchain_extent_};
            ui_ri.layerCount = 1;
            ui_ri.colorAttachmentCount = 1;
            ui_ri.pColorAttachments = &ui_color;

            vkCmdBeginRendering(cmd, &ui_ri);
            overlay_callback_(static_cast<void*>(cmd));
            vkCmdEndRendering(cmd);
        }

        if (timestamp_pool_ != VK_NULL_HANDLE) {
            const std::uint32_t q_end = current_frame_ * 2u + 1u;
            vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestamp_pool_,
                                 q_end);
        }

        const bool capture_requested = !pending_capture_path_.empty();
        const bool do_capture = capture_requested && swapchain_supports_transfer_src_;
        if (capture_requested && !swapchain_supports_transfer_src_) {
            pending_capture_path_.clear();
        }
        GpuBuffer capture_buf;
        if (do_capture) {
            const VkDeviceSize byte_sz = static_cast<VkDeviceSize>(swapchain_extent_.width) *
                                         static_cast<VkDeviceSize>(swapchain_extent_.height) * 4ull;
            auto rb = create_readback_buffer(byte_sz);
            if (rb.ok()) {
                capture_buf = std::move(rb).value();
                cmd_image_barrier2(cmd, swapchain_images_[img_idx], VK_IMAGE_ASPECT_COLOR_BIT,
                                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

                VkBufferImageCopy region{};
                region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                region.imageSubresource.layerCount = 1;
                region.imageExtent = {swapchain_extent_.width, swapchain_extent_.height, 1};
                vkCmdCopyImageToBuffer(cmd, swapchain_images_[img_idx],
                                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, capture_buf.handle(),
                                       1, &region);

                cmd_image_barrier2(cmd, swapchain_images_[img_idx], VK_IMAGE_ASPECT_COLOR_BIT,
                                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                                   VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0,
                                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            } else {
                pending_capture_path_.clear();
                cmd_image_barrier2(
                    cmd, swapchain_images_[img_idx], VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,
                    0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            }
        } else {
            cmd_image_barrier2(
                cmd, swapchain_images_[img_idx], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }

        if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkEndCommandBuffer failed");
        }

        if (vkResetFences(device_, 1, &fs.in_flight) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkResetFences failed");
        }

        VkSemaphoreSubmitInfo wait_sem{};
        wait_sem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        wait_sem.semaphore = fs.image_available;
        wait_sem.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

        VkSemaphoreSubmitInfo signal_sem{};
        signal_sem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        signal_sem.semaphore = image_render_finished_[img_idx];
        signal_sem.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

        VkCommandBufferSubmitInfo cmd_info{};
        cmd_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        cmd_info.commandBuffer = cmd;

        VkSubmitInfo2 submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait_sem;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &cmd_info;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal_sem;

        if (vkQueueSubmit2(graphics_queue_, 1, &submit, fs.in_flight) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkQueueSubmit2 failed");
        }

        if (capture_buf.valid()) {
            const VkResult wait_res =
                vkWaitForFences(device_, 1, &fs.in_flight, VK_TRUE, UINT64_MAX);
            if (wait_res == VK_SUCCESS) {
                write_bmp_from_swapchain(pending_capture_path_, capture_buf.mapped(),
                                         swapchain_extent_.width, swapchain_extent_.height,
                                         swapchain_format_);
            }
            pending_capture_path_.clear();
            if (wait_res != VK_SUCCESS) {
                return Status::error(ErrorCode::GraphicsError,
                                     "vkWaitForFences failed during frame capture");
            }
        }

        VkPresentInfoKHR present{};
        present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &image_render_finished_[img_idx];
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain_;
        present.pImageIndices = &img_idx;

        const VkResult present_res = vkQueuePresentKHR(graphics_queue_, &present);
        if (present_res == VK_ERROR_OUT_OF_DATE_KHR || present_res == VK_SUBOPTIMAL_KHR ||
            acquire_res == VK_SUBOPTIMAL_KHR) {
            if (surface_provider_.framebuffer_extent) {
                if (Status rec_st = recreate_swapchain(surface_provider_.framebuffer_extent());
                    !rec_st.ok()) {
                    return rec_st;
                }
            }
        } else if (present_res != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkQueuePresentKHR failed");
        }

        const auto cpu_end = std::chrono::steady_clock::now();
        const float cpu_ms = std::chrono::duration<float, std::milli>(cpu_end - cpu_start).count();
        stats_.cpu_submit_time_ms = cpu_ms;
        stats_.draw_calls = draw_calls;
        stats_.triangles = triangles;
        update_vram_stats();

        current_frame_ = (current_frame_ + 1u) % config_.frames_in_flight;
        return Status::ok_status();
    }

    void request_frame_capture(const std::filesystem::path& bmp_path) override {
        pending_capture_path_ = bmp_path;
    }

    [[nodiscard]] RendererStats stats() const override { return stats_; }

private:
    Status create_instance() {
        std::uint32_t ext_count = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, nullptr);
        std::vector<VkExtensionProperties> available_exts(ext_count);
        vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, available_exts.data());

        std::vector<std::string> ext_names = surface_provider_.required_instance_extensions();
        bool enable_portability = false;
        if (has_extension(available_exts, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
            ext_names.emplace_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
            enable_portability = true;
        }

        std::vector<const char*> enabled_layers;
        if (config_.enable_validation_layers) {
            std::uint32_t layer_count = 0;
            vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
            std::vector<VkLayerProperties> available_layers(layer_count);
            vkEnumerateInstanceLayerProperties(&layer_count, available_layers.data());
            if (has_layer(available_layers, "VK_LAYER_KHRONOS_validation")) {
                enabled_layers.push_back("VK_LAYER_KHRONOS_validation");
            }
        }

        std::vector<const char*> enabled_exts;
        enabled_exts.reserve(ext_names.size());
        for (const std::string& name : ext_names) {
            enabled_exts.push_back(name.c_str());
        }

        VkApplicationInfo app_info{};
        app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app_info.pApplicationName =
            config_.app_name.empty() ? "vkforge_app" : config_.app_name.c_str();
        app_info.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
        app_info.pEngineName = "vkforge";
        app_info.engineVersion = VK_MAKE_VERSION(1, 0, 0);
        app_info.apiVersion = VK_API_VERSION_1_3;

        VkInstanceCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        ci.pApplicationInfo = &app_info;
        ci.enabledLayerCount = static_cast<std::uint32_t>(enabled_layers.size());
        ci.ppEnabledLayerNames = enabled_layers.data();
        ci.enabledExtensionCount = static_cast<std::uint32_t>(enabled_exts.size());
        ci.ppEnabledExtensionNames = enabled_exts.data();
        if (enable_portability) {
            ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }

        if (vkCreateInstance(&ci, nullptr, &instance_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkCreateInstance failed");
        }
        volkLoadInstanceOnly(instance_);
        return Status::ok_status();
    }

    Status create_surface() {
        void* raw_surface = nullptr;
        Status st = surface_provider_.create_surface(instance_, &raw_surface);
        if (!st.ok()) {
            return st;
        }
        surface_ = static_cast<VkSurfaceKHR>(raw_surface);
        return Status::ok_status();
    }

    Status pick_physical_device() {
        std::uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance_, &count, nullptr);
        if (count == 0u) {
            return Status::error(ErrorCode::GraphicsError, "No Vulkan physical devices found");
        }
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance_, &count, devices.data());

        int best_score = -1;
        for (VkPhysicalDevice pd : devices) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(pd, &props);
            if (props.apiVersion < VK_API_VERSION_1_3) {
                continue;
            }

            VkPhysicalDeviceVulkan13Features feat13{};
            feat13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
            VkPhysicalDeviceFeatures2 feat2{};
            feat2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            feat2.pNext = &feat13;
            vkGetPhysicalDeviceFeatures2(pd, &feat2);
            if (feat13.dynamicRendering == VK_FALSE || feat13.synchronization2 == VK_FALSE) {
                continue;
            }

            std::uint32_t ext_count = 0;
            vkEnumerateDeviceExtensionProperties(pd, nullptr, &ext_count, nullptr);
            std::vector<VkExtensionProperties> dev_exts(ext_count);
            vkEnumerateDeviceExtensionProperties(pd, nullptr, &ext_count, dev_exts.data());
            if (!has_extension(dev_exts, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
                continue;
            }

            std::uint32_t q_count = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &q_count, nullptr);
            std::vector<VkQueueFamilyProperties> q_props(q_count);
            vkGetPhysicalDeviceQueueFamilyProperties(pd, &q_count, q_props.data());

            std::optional<std::uint32_t> chosen_family;
            for (std::uint32_t i = 0; i < q_count; ++i) {
                VkBool32 present_ok = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surface_, &present_ok);
                if ((q_props[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 && present_ok == VK_TRUE) {
                    chosen_family = i;
                    break;
                }
            }
            if (!chosen_family.has_value()) {
                continue;
            }

            int score = 100;
            if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
                score += 1000;
            } else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
                score += 400;
            }

            if (score > best_score) {
                best_score = score;
                physical_device_ = pd;
                graphics_queue_family_ = *chosen_family;
                gpu_props_ = props;
                supports_anisotropy_ = (feat2.features.samplerAnisotropy == VK_TRUE);
                timestamp_valid_bits_ = q_props[*chosen_family].timestampValidBits;
                has_portability_subset_ = has_extension(dev_exts, "VK_KHR_portability_subset");
            }
        }

        if (physical_device_ == VK_NULL_HANDLE) {
            return Status::error(ErrorCode::Unsupported,
                                 "No Vulkan 1.3 GPU supporting Dynamic Rendering + Sync2 found");
        }

        const VkSampleCountFlags sample_mask = gpu_props_.limits.framebufferColorSampleCounts &
                                               gpu_props_.limits.framebufferDepthSampleCounts;
        msaa_samples_ = detail::clamp_msaa_samples(config_.msaa_samples, sample_mask);
        stats_.gpu_name = gpu_props_.deviceName;
        return Status::ok_status();
    }

    Status create_device_and_allocator() {
        const float queue_priority = 1.0f;
        VkDeviceQueueCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qci.queueFamilyIndex = graphics_queue_family_;
        qci.queueCount = 1;
        qci.pQueuePriorities = &queue_priority;

        std::vector<const char*> dev_exts{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        if (has_portability_subset_) {
            dev_exts.push_back("VK_KHR_portability_subset");
        }

        VkPhysicalDeviceVulkan13Features feat13{};
        feat13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        feat13.dynamicRendering = VK_TRUE;
        feat13.synchronization2 = VK_TRUE;

        VkPhysicalDeviceFeatures2 feat2{};
        feat2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        feat2.pNext = &feat13;
        feat2.features.samplerAnisotropy = supports_anisotropy_ ? VK_TRUE : VK_FALSE;

        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.pNext = &feat2;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = static_cast<std::uint32_t>(dev_exts.size());
        dci.ppEnabledExtensionNames = dev_exts.data();

        if (vkCreateDevice(physical_device_, &dci, nullptr, &device_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkCreateDevice failed");
        }
        volkLoadDevice(device_);
        vkGetDeviceQueue(device_, graphics_queue_family_, 0, &graphics_queue_);

        VmaAllocatorCreateInfo vma_ci{};
        vma_ci.vulkanApiVersion = VK_API_VERSION_1_3;
        vma_ci.physicalDevice = physical_device_;
        vma_ci.device = device_;
        vma_ci.instance = instance_;

        VmaVulkanFunctions vma_funcs{};
        if (vmaImportVulkanFunctionsFromVolk(&vma_ci, &vma_funcs) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "vmaImportVulkanFunctionsFromVolk failed");
        }
        vma_ci.pVulkanFunctions = &vma_funcs;

        if (vmaCreateAllocator(&vma_ci, &allocator_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vmaCreateAllocator failed");
        }

        if (timestamp_valid_bits_ > 0u && gpu_props_.limits.timestampPeriod > 0.0f) {
            VkQueryPoolCreateInfo qpi{};
            qpi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
            qpi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qpi.queryCount = config_.frames_in_flight * 2u;
            if (vkCreateQueryPool(device_, &qpi, nullptr, &timestamp_pool_) != VK_SUCCESS) {
                timestamp_pool_ = VK_NULL_HANDLE;
            }
        }

        return Status::ok_status();
    }

    Status create_upload_context() {
        VkCommandPoolCreateInfo pci{};
        pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pci.queueFamilyIndex = graphics_queue_family_;
        if (vkCreateCommandPool(device_, &pci, nullptr, &upload_pool_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to create upload command pool");
        }
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (vkCreateFence(device_, &fci, nullptr, &upload_fence_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to create upload fence");
        }
        return Status::ok_status();
    }

    Status create_descriptors_and_defaults() {
        VkDescriptorSetLayoutBinding frame_binding{};
        frame_binding.binding = 0;
        frame_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        frame_binding.descriptorCount = 1;
        frame_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

        VkDescriptorSetLayoutCreateInfo frame_lci{};
        frame_lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        frame_lci.bindingCount = 1;
        frame_lci.pBindings = &frame_binding;
        if (vkCreateDescriptorSetLayout(device_, &frame_lci, nullptr, &frame_set_layout_) !=
            VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to create frame set layout");
        }

        std::array<VkDescriptorSetLayoutBinding, 4> mat_bindings{};
        mat_bindings[0].binding = 0;
        mat_bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        mat_bindings[0].descriptorCount = 1;
        mat_bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        for (std::uint32_t i = 1; i <= 3; ++i) {
            mat_bindings[i].binding = i;
            mat_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            mat_bindings[i].descriptorCount = 1;
            mat_bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }

        VkDescriptorSetLayoutCreateInfo mat_lci{};
        mat_lci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        mat_lci.bindingCount = static_cast<std::uint32_t>(mat_bindings.size());
        mat_lci.pBindings = mat_bindings.data();
        if (vkCreateDescriptorSetLayout(device_, &mat_lci, nullptr, &material_set_layout_) !=
            VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to create material set layout");
        }

        const std::uint32_t frame_sets_reserve = config_.frames_in_flight * 2u + 8u;
        const std::array<VkDescriptorPoolSize, 2> pool_sizes{{
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, config_.max_materials + frame_sets_reserve},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, config_.max_materials * 3u},
        }};
        VkDescriptorPoolCreateInfo pool_ci{};
        pool_ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_ci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_ci.maxSets = config_.max_materials + frame_sets_reserve;
        pool_ci.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
        pool_ci.pPoolSizes = pool_sizes.data();
        if (vkCreateDescriptorPool(device_, &pool_ci, nullptr, &descriptor_pool_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to create descriptor pool");
        }

        VkSamplerCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sci.minLod = 0.0f;
        sci.maxLod = VK_LOD_CLAMP_NONE;
        if (supports_anisotropy_ && config_.max_anisotropy > 1.0f) {
            sci.anisotropyEnable = VK_TRUE;
            sci.maxAnisotropy =
                std::min(config_.max_anisotropy, gpu_props_.limits.maxSamplerAnisotropy);
        }
        if (vkCreateSampler(device_, &sci, nullptr, &default_sampler_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to create default sampler");
        }

        const std::array<std::uint8_t, 4> white_px{255, 255, 255, 255};
        const std::array<std::uint8_t, 4> flat_normal_px{128, 128, 255, 255};
        auto alb = upload_rgba8_image(1, 1, white_px.data(), white_px.size(),
                                      VK_FORMAT_R8G8B8A8_SRGB, false);
        if (!alb.ok()) {
            return Status::error(alb.error().code, alb.error().message);
        }
        default_albedo_ = std::move(alb).value();

        auto nrm = upload_rgba8_image(1, 1, flat_normal_px.data(), flat_normal_px.size(),
                                      VK_FORMAT_R8G8B8A8_UNORM, false);
        if (!nrm.ok()) {
            return Status::error(nrm.error().code, nrm.error().message);
        }
        default_normal_ = std::move(nrm).value();

        auto mr = upload_rgba8_image(1, 1, white_px.data(), white_px.size(),
                                     VK_FORMAT_R8G8B8A8_UNORM, false);
        if (!mr.ok()) {
            return Status::error(mr.error().code, mr.error().message);
        }
        default_mr_ = std::move(mr).value();

        initialized_ = true;
        auto def_mat =
            create_material(MaterialData{}, TextureHandle{}, TextureHandle{}, TextureHandle{});
        initialized_ = false;
        if (!def_mat.ok()) {
            return Status::error(def_mat.error().code, def_mat.error().message);
        }
        default_material_ = def_mat.value();
        return Status::ok_status();
    }

    Status create_swapchain(Extent2D requested_extent) {
        VkSurfaceCapabilitiesKHR caps{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_device_, surface_, &caps) !=
            VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed");
        }

        std::uint32_t fmt_count = 0;
        if (vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device_, surface_, &fmt_count, nullptr) !=
                VK_SUCCESS ||
            fmt_count == 0u) {
            return Status::error(ErrorCode::GraphicsError, "No Vulkan surface formats available");
        }
        std::vector<VkSurfaceFormatKHR> formats(fmt_count);
        if (vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device_, surface_, &fmt_count,
                                                 formats.data()) != VK_SUCCESS ||
            formats.empty()) {
            return Status::error(ErrorCode::GraphicsError,
                                 "vkGetPhysicalDeviceSurfaceFormatsKHR failed");
        }

        // Prefer UNORM swapchains so the PBR shader applies exact linear->sRGB encoding once
        // and 2D UI overlays (e.g. Dear ImGui) output sRGB colors without double-gamma washout.
        VkSurfaceFormatKHR chosen_fmt = formats[0];
        bool picked_unorm = false;
        for (const VkSurfaceFormatKHR& f : formats) {
            if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen_fmt = f;
                picked_unorm = true;
                break;
            }
        }
        if (!picked_unorm) {
            for (const VkSurfaceFormatKHR& f : formats) {
                if ((f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) &&
                    f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                    chosen_fmt = f;
                    break;
                }
            }
        }
        swapchain_format_ = chosen_fmt.format;

        std::uint32_t pm_count = 0;
        if (vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device_, surface_, &pm_count,
                                                      nullptr) != VK_SUCCESS ||
            pm_count == 0u) {
            return Status::error(ErrorCode::GraphicsError,
                                 "No Vulkan surface present modes available");
        }
        std::vector<VkPresentModeKHR> modes(pm_count);
        if (vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device_, surface_, &pm_count,
                                                      modes.data()) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "vkGetPhysicalDeviceSurfacePresentModesKHR failed");
        }
        const VkPresentModeKHR chosen_pm = detail::select_present_mode(config_.present_mode, modes);
        stats_.active_present_mode = detail::to_present_mode(chosen_pm);

        if (caps.currentExtent.width != UINT32_MAX) {
            swapchain_extent_ = caps.currentExtent;
        } else {
            swapchain_extent_.width = std::clamp(requested_extent.width, caps.minImageExtent.width,
                                                 caps.maxImageExtent.width);
            swapchain_extent_.height = std::clamp(
                requested_extent.height, caps.minImageExtent.height, caps.maxImageExtent.height);
        }
        if (swapchain_extent_.width == 0u || swapchain_extent_.height == 0u) {
            return Status::ok_status();
        }

        std::uint32_t img_count = caps.minImageCount + 1u;
        if (caps.maxImageCount > 0u && img_count > caps.maxImageCount) {
            img_count = caps.maxImageCount;
        }
        swapchain_min_image_count_ = std::max(2u, caps.minImageCount);

        VkCompositeAlphaFlagBitsKHR composite_alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if ((caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0) {
            const std::array<VkCompositeAlphaFlagBitsKHR, 3> fallbacks{
                VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
                VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
            };
            for (VkCompositeAlphaFlagBitsKHR candidate : fallbacks) {
                if ((caps.supportedCompositeAlpha & candidate) != 0) {
                    composite_alpha = candidate;
                    break;
                }
            }
        }

        swapchain_supports_transfer_src_ =
            (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
        VkSwapchainCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        sci.surface = surface_;
        sci.minImageCount = img_count;
        sci.imageFormat = chosen_fmt.format;
        sci.imageColorSpace = chosen_fmt.colorSpace;
        sci.imageExtent = swapchain_extent_;
        sci.imageArrayLayers = 1;
        sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                         (swapchain_supports_transfer_src_ ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0u);
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sci.preTransform = caps.currentTransform;
        sci.compositeAlpha = composite_alpha;
        sci.presentMode = chosen_pm;
        sci.clipped = VK_TRUE;

        if (vkCreateSwapchainKHR(device_, &sci, nullptr, &swapchain_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkCreateSwapchainKHR failed");
        }

        std::uint32_t actual_count = 0;
        if (vkGetSwapchainImagesKHR(device_, swapchain_, &actual_count, nullptr) != VK_SUCCESS ||
            actual_count == 0u) {
            return Status::error(ErrorCode::GraphicsError, "vkGetSwapchainImagesKHR failed");
        }
        swapchain_images_.resize(actual_count);
        if (vkGetSwapchainImagesKHR(device_, swapchain_, &actual_count, swapchain_images_.data()) !=
            VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "vkGetSwapchainImagesKHR image fetch failed");
        }

        swapchain_views_.resize(actual_count, VK_NULL_HANDLE);
        image_render_finished_.resize(actual_count, VK_NULL_HANDLE);
        VkSemaphoreCreateInfo sem_ci{};
        sem_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        for (std::uint32_t i = 0; i < actual_count; ++i) {
            VkImageViewCreateInfo vci{};
            vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            vci.image = swapchain_images_[i];
            vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vci.format = swapchain_format_;
            vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            vci.subresourceRange.levelCount = 1;
            vci.subresourceRange.layerCount = 1;
            if (vkCreateImageView(device_, &vci, nullptr, &swapchain_views_[i]) != VK_SUCCESS) {
                return Status::error(ErrorCode::GraphicsError, "Failed to create swapchain view");
            }
            if (vkCreateSemaphore(device_, &sem_ci, nullptr, &image_render_finished_[i]) !=
                VK_SUCCESS) {
                return Status::error(ErrorCode::GraphicsError,
                                     "Failed to create per-image render semaphore");
            }
        }

        auto depth =
            create_image(swapchain_extent_, depth_format_, msaa_samples_, 1,
                         VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        if (!depth.ok()) {
            return Status::error(depth.error().code, depth.error().message);
        }
        depth_image_ = std::move(depth).value();

        if (msaa_samples_ > VK_SAMPLE_COUNT_1_BIT) {
            auto msaa =
                create_image(swapchain_extent_, swapchain_format_, msaa_samples_, 1,
                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
            if (!msaa.ok()) {
                return Status::error(msaa.error().code, msaa.error().message);
            }
            msaa_color_ = std::move(msaa).value();
        }

        ++swapchain_generation_;
        return Status::ok_status();
    }

    void destroy_swapchain() noexcept {
        msaa_color_.reset();
        depth_image_.reset();
        for (VkSemaphore sem : image_render_finished_) {
            if (sem != VK_NULL_HANDLE) {
                vkDestroySemaphore(device_, sem, nullptr);
            }
        }
        image_render_finished_.clear();
        for (VkImageView view : swapchain_views_) {
            if (view != VK_NULL_HANDLE) {
                vkDestroyImageView(device_, view, nullptr);
            }
        }
        swapchain_views_.clear();
        swapchain_images_.clear();
        if (swapchain_ != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(device_, swapchain_, nullptr);
            swapchain_ = VK_NULL_HANDLE;
        }
    }

    Status recreate_swapchain(Extent2D new_extent) {
        if (!new_extent.valid()) {
            return Status::ok_status();
        }
        const VkFormat old_format = swapchain_format_;
        wait_idle();
        destroy_swapchain();
        Status st = create_swapchain(new_extent);
        if (!st.ok()) {
            return st;
        }
        if (swapchain_format_ != old_format && pbr_pipeline_ != VK_NULL_HANDLE) {
            if (pbr_pipeline_doublesided_ != VK_NULL_HANDLE) {
                vkDestroyPipeline(device_, pbr_pipeline_doublesided_, nullptr);
                pbr_pipeline_doublesided_ = VK_NULL_HANDLE;
            }
            vkDestroyPipeline(device_, pbr_pipeline_, nullptr);
            pbr_pipeline_ = VK_NULL_HANDLE;
            if (pipeline_layout_ != VK_NULL_HANDLE) {
                vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
                pipeline_layout_ = VK_NULL_HANDLE;
            }
            return create_pbr_pipeline();
        }
        return Status::ok_status();
    }

    Status allocate_frame_ubo_and_set(GpuBuffer& out_ubo, VkDescriptorSet& out_set) {
        auto ubo = create_host_visible_buffer(sizeof(GpuFrameUniforms),
                                              VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        if (!ubo.ok()) {
            return Status::error(ubo.error().code, ubo.error().message);
        }
        out_ubo = std::move(ubo).value();

        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = descriptor_pool_;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &frame_set_layout_;
        if (vkAllocateDescriptorSets(device_, &dsai, &out_set) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "Failed to allocate frame descriptor set");
        }

        VkDescriptorBufferInfo bi{};
        bi.buffer = out_ubo.handle();
        bi.offset = 0;
        bi.range = sizeof(GpuFrameUniforms);

        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = out_set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo = &bi;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        return Status::ok_status();
    }

    Status create_frame_resources() {
        frames_.resize(config_.frames_in_flight);
        for (std::uint32_t i = 0; i < config_.frames_in_flight; ++i) {
            FrameSync& fs = frames_[i];

            VkCommandPoolCreateInfo pci{};
            pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            pci.queueFamilyIndex = graphics_queue_family_;
            if (vkCreateCommandPool(device_, &pci, nullptr, &fs.command_pool) != VK_SUCCESS) {
                return Status::error(ErrorCode::GraphicsError, "Failed to create frame pool");
            }

            VkCommandBufferAllocateInfo cbai{};
            cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            cbai.commandPool = fs.command_pool;
            cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            cbai.commandBufferCount = 1;
            if (vkAllocateCommandBuffers(device_, &cbai, &fs.command_buffer) != VK_SUCCESS) {
                return Status::error(ErrorCode::GraphicsError, "Failed to allocate command buffer");
            }

            VkSemaphoreCreateInfo sci{};
            sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            if (vkCreateSemaphore(device_, &sci, nullptr, &fs.image_available) != VK_SUCCESS) {
                return Status::error(ErrorCode::GraphicsError,
                                     "Failed to create acquire semaphore");
            }

            VkFenceCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (vkCreateFence(device_, &fci, nullptr, &fs.in_flight) != VK_SUCCESS) {
                return Status::error(ErrorCode::GraphicsError, "Failed to create frame fence");
            }

            if (Status st = allocate_frame_ubo_and_set(fs.frame_ubo, fs.frame_set); !st.ok()) {
                return st;
            }
            if (Status st = allocate_frame_ubo_and_set(fs.overlay_ubo, fs.overlay_set); !st.ok()) {
                return st;
            }
        }
        return Status::ok_status();
    }

    void destroy_frame_resources() noexcept {
        for (FrameSync& fs : frames_) {
            fs.overlay_ubo.reset();
            fs.frame_ubo.reset();
            if (fs.in_flight != VK_NULL_HANDLE) {
                vkDestroyFence(device_, fs.in_flight, nullptr);
            }
            if (fs.image_available != VK_NULL_HANDLE) {
                vkDestroySemaphore(device_, fs.image_available, nullptr);
            }
            if (fs.command_pool != VK_NULL_HANDLE) {
                vkDestroyCommandPool(device_, fs.command_pool, nullptr);
            }
        }
        frames_.clear();
    }

    Result<ScopedShaderModule> create_shader_module(const std::filesystem::path& path) {
        auto words = detail::load_spirv_words(path);
        if (!words.ok()) {
            return Result<ScopedShaderModule>(words.error());
        }
        VkShaderModuleCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        ci.codeSize = words.value().size() * sizeof(std::uint32_t);
        ci.pCode = words.value().data();
        VkShaderModule mod = VK_NULL_HANDLE;
        if (vkCreateShaderModule(device_, &ci, nullptr, &mod) != VK_SUCCESS) {
            return Result<ScopedShaderModule>(ErrorCode::GraphicsError,
                                              "vkCreateShaderModule failed: " + path.string());
        }
        return ScopedShaderModule(device_, mod);
    }

    Status create_pbr_pipeline() {
        auto vert = create_shader_module(config_.shader_dir / "pbr.vert.spv");
        if (!vert.ok()) {
            return Status::error(vert.error().code, vert.error().message);
        }
        auto frag = create_shader_module(config_.shader_dir / "pbr.frag.spv");
        if (!frag.ok()) {
            return Status::error(frag.error().code, frag.error().message);
        }

        const std::array<VkDescriptorSetLayout, 2> layouts{frame_set_layout_, material_set_layout_};
        VkPushConstantRange pc_range{};
        pc_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        pc_range.offset = 0;
        pc_range.size = sizeof(DrawPushConstants);

        VkPipelineLayoutCreateInfo plci{};
        plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plci.setLayoutCount = static_cast<std::uint32_t>(layouts.size());
        plci.pSetLayouts = layouts.data();
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pc_range;
        if (vkCreatePipelineLayout(device_, &plci, nullptr, &pipeline_layout_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkCreatePipelineLayout failed");
        }

        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vert.value().handle();
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = frag.value().handle();
        stages[1].pName = "main";

        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(Vertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        const std::array<VkVertexInputAttributeDescription, 4> attrs{{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, tangent)},
            {3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
        }};

        VkPipelineVertexInputStateCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &binding;
        vi.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attrs.size());
        vi.pVertexAttributeDescriptions = attrs.data();

        VkPipelineInputAssemblyStateCreateInfo ia{};
        ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkPipelineViewportStateCreateInfo vp{};
        vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vp.viewportCount = 1;
        vp.scissorCount = 1;

        // With Y-down Vulkan clip space (proj[1][1] < 0), right-handed CCW world triangles map to
        // negative signed framebuffer area, which Vulkan defines as
        // VK_FRONT_FACE_COUNTER_CLOCKWISE.
        VkPipelineRasterizationStateCreateInfo rs{};
        rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_BACK_BIT;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = msaa_samples_;

        // Infinite Reverse-Z depth test (near=1.0, infinity=0.0, clear=0.0).
        VkPipelineDepthStencilStateCreateInfo ds{};
        ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;

        VkPipelineColorBlendAttachmentState cb_att{};
        cb_att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

        VkPipelineColorBlendStateCreateInfo cb{};
        cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.attachmentCount = 1;
        cb.pAttachments = &cb_att;

        const std::array<VkDynamicState, 2> dyn_states{VK_DYNAMIC_STATE_VIEWPORT,
                                                       VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dyn.dynamicStateCount = static_cast<std::uint32_t>(dyn_states.size());
        dyn.pDynamicStates = dyn_states.data();

        VkPipelineRenderingCreateInfo prci{};
        prci.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        prci.colorAttachmentCount = 1;
        prci.pColorAttachmentFormats = &swapchain_format_;
        prci.depthAttachmentFormat = depth_format_;

        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.pNext = &prci;
        gpci.stageCount = static_cast<std::uint32_t>(stages.size());
        gpci.pStages = stages.data();
        gpci.pVertexInputState = &vi;
        gpci.pInputAssemblyState = &ia;
        gpci.pViewportState = &vp;
        gpci.pRasterizationState = &rs;
        gpci.pMultisampleState = &ms;
        gpci.pDepthStencilState = &ds;
        gpci.pColorBlendState = &cb;
        gpci.pDynamicState = &dyn;
        gpci.layout = pipeline_layout_;

        if (vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gpci, nullptr, &pbr_pipeline_) !=
            VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkCreateGraphicsPipelines failed");
        }

        rs.cullMode = VK_CULL_MODE_NONE;
        if (vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gpci, nullptr,
                                      &pbr_pipeline_doublesided_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "vkCreateGraphicsPipelines (double-sided) failed");
        }
        return Status::ok_status();
    }

    Result<GpuBuffer> create_host_visible_buffer(VkDeviceSize size, VkBufferUsageFlags usage) {
        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = size;
        bci.usage = usage;

        VmaAllocationCreateInfo aci{};
        aci.usage = VMA_MEMORY_USAGE_AUTO;
        aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                    VMA_ALLOCATION_CREATE_MAPPED_BIT;

        VkBuffer buf = VK_NULL_HANDLE;
        VmaAllocation alloc = VK_NULL_HANDLE;
        VmaAllocationInfo info{};
        if (vmaCreateBuffer(allocator_, &bci, &aci, &buf, &alloc, &info) != VK_SUCCESS) {
            return Result<GpuBuffer>(ErrorCode::OutOfMemory, "Failed to allocate host buffer");
        }
        return GpuBuffer(allocator_, buf, alloc, size, info.pMappedData);
    }

    Result<GpuBuffer> create_device_buffer_from_data(const void* data, VkDeviceSize size,
                                                     VkBufferUsageFlags usage) {
        auto staging = create_host_visible_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        if (!staging.ok()) {
            return staging;
        }
        std::memcpy(staging.value().mapped(), data, static_cast<std::size_t>(size));

        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = size;
        bci.usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

        VmaAllocationCreateInfo aci{};
        aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

        VkBuffer buf = VK_NULL_HANDLE;
        VmaAllocation alloc = VK_NULL_HANDLE;
        if (vmaCreateBuffer(allocator_, &bci, &aci, &buf, &alloc, nullptr) != VK_SUCCESS) {
            return Result<GpuBuffer>(ErrorCode::OutOfMemory, "Failed to allocate device buffer");
        }
        GpuBuffer device_buf(allocator_, buf, alloc, size);

        Status st = submit_immediate([&](VkCommandBuffer cmd) {
            VkBufferCopy copy{};
            copy.size = size;
            vkCmdCopyBuffer(cmd, staging.value().handle(), device_buf.handle(), 1, &copy);
        });
        if (!st.ok()) {
            return Result<GpuBuffer>(st.code(), st.message());
        }
        return device_buf;
    }

    Result<GpuImage> create_image(VkExtent2D extent, VkFormat format, VkSampleCountFlagBits samples,
                                  std::uint32_t mip_levels, VkImageUsageFlags usage,
                                  VkImageAspectFlags aspect) {
        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = format;
        ici.extent = {extent.width, extent.height, 1};
        ici.mipLevels = std::max(1u, mip_levels);
        ici.arrayLayers = 1;
        ici.samples = samples;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = usage;

        VmaAllocationCreateInfo aci{};
        aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

        VkImage img = VK_NULL_HANDLE;
        VmaAllocation alloc = VK_NULL_HANDLE;
        if (vmaCreateImage(allocator_, &ici, &aci, &img, &alloc, nullptr) != VK_SUCCESS) {
            return Result<GpuImage>(ErrorCode::OutOfMemory, "Failed to allocate GPU image");
        }

        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = img;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = format;
        vci.subresourceRange.aspectMask = aspect;
        vci.subresourceRange.baseMipLevel = 0;
        vci.subresourceRange.levelCount = std::max(1u, mip_levels);
        vci.subresourceRange.layerCount = 1;

        VkImageView view = VK_NULL_HANDLE;
        if (vkCreateImageView(device_, &vci, nullptr, &view) != VK_SUCCESS) {
            vmaDestroyImage(allocator_, img, alloc);
            return Result<GpuImage>(ErrorCode::GraphicsError, "Failed to create image view");
        }
        return GpuImage(device_, allocator_, img, alloc, view, format, extent,
                        std::max(1u, mip_levels));
    }

    Result<GpuBuffer> create_readback_buffer(VkDeviceSize size) {
        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = size;
        bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;

        VmaAllocationCreateInfo aci{};
        aci.usage = VMA_MEMORY_USAGE_AUTO;
        aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

        VkBuffer buf = VK_NULL_HANDLE;
        VmaAllocation alloc = VK_NULL_HANDLE;
        VmaAllocationInfo info{};
        if (vmaCreateBuffer(allocator_, &bci, &aci, &buf, &alloc, &info) != VK_SUCCESS) {
            return Result<GpuBuffer>(ErrorCode::OutOfMemory, "Failed to allocate readback buffer");
        }
        return GpuBuffer(allocator_, buf, alloc, size, info.pMappedData);
    }

    static void write_bmp_from_swapchain(const std::filesystem::path& path, const void* mapped,
                                         std::uint32_t width, std::uint32_t height,
                                         VkFormat format) {
        if (mapped == nullptr || width == 0u || height == 0u) {
            return;
        }
        std::error_code ec;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        const std::uint32_t row_bytes = width * 3u;
        const std::uint32_t row_padded = (row_bytes + 3u) & ~3u;
        const std::uint32_t pixel_bytes = row_padded * height;
        const std::uint32_t file_size = 54u + pixel_bytes;

        std::array<std::uint8_t, 54> hdr{};
        hdr[0] = 'B';
        hdr[1] = 'M';
        std::memcpy(&hdr[2], &file_size, 4);
        const std::uint32_t offset = 54u;
        std::memcpy(&hdr[10], &offset, 4);
        const std::uint32_t dib_sz = 40u;
        std::memcpy(&hdr[14], &dib_sz, 4);
        std::memcpy(&hdr[18], &width, 4);
        std::memcpy(&hdr[22], &height, 4);
        const std::uint16_t planes = 1u;
        const std::uint16_t bpp = 24u;
        std::memcpy(&hdr[26], &planes, 2);
        std::memcpy(&hdr[28], &bpp, 2);
        std::memcpy(&hdr[34], &pixel_bytes, 4);

        const bool is_bgra =
            (format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB);
        const bool is_rgba =
            (format == VK_FORMAT_R8G8B8A8_UNORM || format == VK_FORMAT_R8G8B8A8_SRGB);
        if (!is_bgra && !is_rgba) {
            return;
        }
        const auto* src = static_cast<const std::uint8_t*>(mapped);
        std::vector<std::uint8_t> row(row_padded, 0u);

        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            return;
        }
        out.write(reinterpret_cast<const char*>(hdr.data()),
                  static_cast<std::streamsize>(hdr.size()));
        for (std::uint32_t y = 0; y < height; ++y) {
            const std::uint32_t src_y = height - 1u - y;
            const std::uint8_t* src_row = src + static_cast<std::size_t>(src_y) * width * 4u;
            for (std::uint32_t x = 0; x < width; ++x) {
                const std::uint8_t c0 = src_row[x * 4u + 0u];
                const std::uint8_t c1 = src_row[x * 4u + 1u];
                const std::uint8_t c2 = src_row[x * 4u + 2u];
                row[x * 3u + 0u] = is_bgra ? c0 : c2; // B
                row[x * 3u + 1u] = c1;                // G
                row[x * 3u + 2u] = is_bgra ? c2 : c0; // R
            }
            out.write(reinterpret_cast<const char*>(row.data()),
                      static_cast<std::streamsize>(row.size()));
        }
    }

    bool supports_linear_blit(VkFormat format) const noexcept {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(physical_device_, format, &props);
        constexpr VkFormatFeatureFlags kRequired =
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_BLIT_SRC_BIT |
            VK_FORMAT_FEATURE_BLIT_DST_BIT;
        return (props.optimalTilingFeatures & kRequired) == kRequired;
    }

    Result<GpuImage> upload_rgba8_image(std::uint32_t width, std::uint32_t height,
                                        const std::uint8_t* pixels, std::size_t byte_count,
                                        VkFormat format, bool generate_mipmaps) {
        auto staging = create_host_visible_buffer(static_cast<VkDeviceSize>(byte_count),
                                                  VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        if (!staging.ok()) {
            return Result<GpuImage>(staging.error());
        }
        std::memcpy(staging.value().mapped(), pixels, byte_count);

        const bool use_mips =
            generate_mipmaps && (width > 1u || height > 1u) && supports_linear_blit(format);
        const std::uint32_t mip_levels =
            use_mips ? detail::calculate_mip_levels(width, height) : 1u;

        VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (mip_levels > 1u) {
            usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        }

        auto image = create_image({width, height}, format, VK_SAMPLE_COUNT_1_BIT, mip_levels, usage,
                                  VK_IMAGE_ASPECT_COLOR_BIT);
        if (!image.ok()) {
            return image;
        }

        Status st = submit_immediate([&](VkCommandBuffer cmd) {
            cmd_image_barrier2(cmd, image.value().handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                               VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_2_COPY_BIT,
                               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, mip_levels);

            VkBufferImageCopy region{};
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.mipLevel = 0;
            region.imageSubresource.layerCount = 1;
            region.imageExtent = {width, height, 1};
            vkCmdCopyBufferToImage(cmd, staging.value().handle(), image.value().handle(),
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

            if (mip_levels == 1u) {
                cmd_image_barrier2(cmd, image.value().handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, 1);
            } else {
                std::int32_t mip_w = static_cast<std::int32_t>(width);
                std::int32_t mip_h = static_cast<std::int32_t>(height);

                for (std::uint32_t i = 1; i < mip_levels; ++i) {
                    cmd_image_barrier2(cmd, image.value().handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                                       VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                       VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
                                       VK_ACCESS_2_TRANSFER_READ_BIT,
                                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, i - 1, 1);

                    const std::int32_t next_w = std::max(1, mip_w / 2);
                    const std::int32_t next_h = std::max(1, mip_h / 2);

                    VkImageBlit blit{};
                    blit.srcOffsets[0] = {0, 0, 0};
                    blit.srcOffsets[1] = {mip_w, mip_h, 1};
                    blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                    blit.srcSubresource.mipLevel = i - 1;
                    blit.srcSubresource.layerCount = 1;
                    blit.dstOffsets[0] = {0, 0, 0};
                    blit.dstOffsets[1] = {next_w, next_h, 1};
                    blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                    blit.dstSubresource.mipLevel = i;
                    blit.dstSubresource.layerCount = 1;

                    vkCmdBlitImage(cmd, image.value().handle(),
                                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.value().handle(),
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                                   VK_FILTER_LINEAR);

                    cmd_image_barrier2(cmd, image.value().handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                                       VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                                       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                       VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, i - 1, 1);

                    mip_w = next_w;
                    mip_h = next_h;
                }

                cmd_image_barrier2(cmd, image.value().handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                                   VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, mip_levels - 1, 1);
            }
        });
        if (!st.ok()) {
            return Result<GpuImage>(st.code(), st.message());
        }
        return image;
    }

    template <typename RecordFn> Status submit_immediate(RecordFn&& record) {
        if (vkResetCommandPool(device_, upload_pool_, 0) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to reset upload command pool");
        }
        VkCommandBufferAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = upload_pool_;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;

        VkCommandBuffer cmd = VK_NULL_HANDLE;
        if (vkAllocateCommandBuffers(device_, &ai, &cmd) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to allocate upload cmd buffer");
        }

        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to begin upload command buffer");
        }
        record(cmd);
        if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to end upload command buffer");
        }

        VkCommandBufferSubmitInfo cbsi{};
        cbsi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        cbsi.commandBuffer = cmd;

        VkSubmitInfo2 si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        si.commandBufferInfoCount = 1;
        si.pCommandBufferInfos = &cbsi;

        if (vkResetFences(device_, 1, &upload_fence_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to reset upload fence");
        }
        if (vkQueueSubmit2(graphics_queue_, 1, &si, upload_fence_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "Immediate upload vkQueueSubmit2 failed");
        }
        if (vkWaitForFences(device_, 1, &upload_fence_, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed waiting on upload fence");
        }
        return Status::ok_status();
    }

    GpuFrameUniforms build_frame_ubo(const FrameDesc& frame, const Mat4& vp) const noexcept {
        GpuFrameUniforms ubo{};
        ubo.view_proj = vp;
        ubo.camera_pos_exposure = {frame.camera_position[0], frame.camera_position[1],
                                   frame.camera_position[2], frame.lighting.exposure};
        const Float3 sun_dir =
            detail::safe_normalize3(frame.lighting.sun.direction, {0.0f, -1.0f, 0.0f});
        ubo.sun_dir_intensity = {sun_dir[0], sun_dir[1], sun_dir[2], frame.lighting.sun.intensity};

        const std::uint32_t light_count = static_cast<std::uint32_t>(
            std::min<std::size_t>(frame.lighting.point_lights.size(), detail::kMaxPointLights));
        ubo.sun_color_point_count = {frame.lighting.sun.color[0], frame.lighting.sun.color[1],
                                     frame.lighting.sun.color[2], static_cast<float>(light_count)};
        ubo.sky_ambient_encode_srgb = {frame.lighting.sky_ambient[0], frame.lighting.sky_ambient[1],
                                       frame.lighting.sky_ambient[2],
                                       detail::is_srgb_format(swapchain_format_) ? 0.0f : 1.0f};
        ubo.ground_ambient_fog = {frame.lighting.ground_ambient[0],
                                  frame.lighting.ground_ambient[1],
                                  frame.lighting.ground_ambient[2], frame.lighting.fog_strength};

        for (std::uint32_t i = 0; i < light_count; ++i) {
            const PointLight& pl = frame.lighting.point_lights[i];
            ubo.point_lights[i].pos_range = {pl.position[0], pl.position[1], pl.position[2],
                                             pl.range};
            ubo.point_lights[i].color_intensity = {pl.color[0], pl.color[1], pl.color[2],
                                                   pl.intensity};
        }
        return ubo;
    }

    void update_frame_uniforms(FrameSync& fs, const FrameDesc& frame) const noexcept {
        const GpuFrameUniforms main_ubo = build_frame_ubo(frame, frame.view_proj);
        std::memcpy(fs.frame_ubo.mapped(), &main_ubo, sizeof(main_ubo));

        if (!frame.overlay_instances.empty() && frame.has_overlay_view_proj) {
            GpuFrameUniforms ov_ubo = main_ubo;
            ov_ubo.view_proj = frame.overlay_view_proj;
            ov_ubo.ground_ambient_fog[3] = 0.0f; // Never fog the close-up weapon viewmodel.
            std::memcpy(fs.overlay_ubo.mapped(), &ov_ubo, sizeof(ov_ubo));
        }
    }

    static float srgb_channel_to_linear(float c) noexcept {
        const float s = std::clamp(c, 0.0f, 1.0f);
        return s <= 0.04045f ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
    }

    void begin_scene_rendering(VkCommandBuffer cmd, VkImageView swapchain_view,
                               const Float4& clear_color, bool clear_color_buf,
                               bool resolve_now) const noexcept {
        VkRenderingAttachmentInfo color_att{};
        color_att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color_att.loadOp =
            clear_color_buf ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        if (detail::is_srgb_format(swapchain_format_)) {
            color_att.clearValue.color.float32[0] = srgb_channel_to_linear(clear_color[0]);
            color_att.clearValue.color.float32[1] = srgb_channel_to_linear(clear_color[1]);
            color_att.clearValue.color.float32[2] = srgb_channel_to_linear(clear_color[2]);
            color_att.clearValue.color.float32[3] = clear_color[3];
        } else {
            color_att.clearValue.color.float32[0] = clear_color[0];
            color_att.clearValue.color.float32[1] = clear_color[1];
            color_att.clearValue.color.float32[2] = clear_color[2];
            color_att.clearValue.color.float32[3] = clear_color[3];
        }

        if (msaa_samples_ > VK_SAMPLE_COUNT_1_BIT && msaa_color_.valid()) {
            color_att.imageView = msaa_color_.view();
            color_att.storeOp =
                resolve_now ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
            if (resolve_now) {
                color_att.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
                color_att.resolveImageView = swapchain_view;
                color_att.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            }
        } else {
            color_att.imageView = swapchain_view;
            color_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        }

        VkRenderingAttachmentInfo depth_att{};
        depth_att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth_att.imageView = depth_image_.view();
        depth_att.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        depth_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth_att.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth_att.clearValue.depthStencil = {0.0f, 0};

        VkRenderingInfo ri{};
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea = {{0, 0}, swapchain_extent_};
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &color_att;
        ri.pDepthAttachment = &depth_att;

        vkCmdBeginRendering(cmd, &ri);
    }

    void bind_pbr_state(VkCommandBuffer cmd, VkDescriptorSet frame_set) const noexcept {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pbr_pipeline_);

        VkViewport vp{};
        vp.width = static_cast<float>(swapchain_extent_.width);
        vp.height = static_cast<float>(swapchain_extent_.height);
        vp.minDepth = 0.0f;
        vp.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &vp);

        VkRect2D scissor{{0, 0}, swapchain_extent_};
        vkCmdSetScissor(cmd, 0, 1, &scissor);

        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1,
                                &frame_set, 0, nullptr);
    }

    void record_instance_list(VkCommandBuffer cmd, const std::vector<DrawInstance>& instances,
                              std::uint32_t& draw_calls, std::uint32_t& triangles) const noexcept {
        VkPipeline bound_pipe = pbr_pipeline_;
        VkDescriptorSet bound_mat = VK_NULL_HANDLE;
        VkBuffer bound_vb = VK_NULL_HANDLE;
        VkBuffer bound_ib = VK_NULL_HANDLE;

        for (const DrawInstance& inst : instances) {
            if (!inst.mesh.valid() || inst.mesh.value >= meshes_.size() ||
                !meshes_[inst.mesh.value].alive) {
                continue;
            }
            const GpuMesh& mesh = meshes_[inst.mesh.value];

            MaterialHandle mat_h = inst.material;
            if (!mat_h.valid() || mat_h.value >= materials_.size() ||
                !materials_[mat_h.value].alive) {
                mat_h = default_material_;
            }
            if (!mat_h.valid() || mat_h.value >= materials_.size() ||
                !materials_[mat_h.value].alive) {
                continue;
            }
            const VkPipeline desired_pipe = (materials_[mat_h.value].double_sided &&
                                             pbr_pipeline_doublesided_ != VK_NULL_HANDLE)
                                                ? pbr_pipeline_doublesided_
                                                : pbr_pipeline_;
            if (desired_pipe != bound_pipe) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, desired_pipe);
                bound_pipe = desired_pipe;
            }
            const VkDescriptorSet mat_set = materials_[mat_h.value].descriptor_set;
            if (mat_set != bound_mat) {
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 1,
                                        1, &mat_set, 0, nullptr);
                bound_mat = mat_set;
            }

            DrawPushConstants pc{};
            pc.model = inst.model_matrix;
            pc.tint_color = inst.tint_color;
            pc.custom_params = inst.custom_params;
            vkCmdPushConstants(cmd, pipeline_layout_,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(DrawPushConstants), &pc);

            const VkBuffer vb = mesh.vertex_buffer.handle();
            const VkBuffer ib = mesh.index_buffer.handle();
            if (vb != bound_vb) {
                const VkDeviceSize offset = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &offset);
                bound_vb = vb;
            }
            if (ib != bound_ib) {
                vkCmdBindIndexBuffer(cmd, ib, 0, VK_INDEX_TYPE_UINT32);
                bound_ib = ib;
            }
            vkCmdDrawIndexed(cmd, mesh.index_count, 1, 0, 0, 0);

            ++draw_calls;
            triangles += mesh.index_count / 3u;
        }
    }

    void read_gpu_timestamps(std::uint32_t frame_idx) noexcept {
        if (timestamp_pool_ == VK_NULL_HANDLE || !frames_[frame_idx].timestamp_written) {
            return;
        }
        std::array<std::uint64_t, 2> timestamps{};
        const VkResult res =
            vkGetQueryPoolResults(device_, timestamp_pool_, frame_idx * 2u, 2, sizeof(timestamps),
                                  timestamps.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
        if (res == VK_SUCCESS) {
            const std::uint64_t mask = (timestamp_valid_bits_ > 0u && timestamp_valid_bits_ < 64u)
                                           ? ((1ull << timestamp_valid_bits_) - 1ull)
                                           : UINT64_MAX;
            const std::uint64_t delta_ticks = (timestamps[1] - timestamps[0]) & mask;
            const double delta_ns = static_cast<double>(delta_ticks) *
                                    static_cast<double>(gpu_props_.limits.timestampPeriod);
            stats_.gpu_frame_time_ms = static_cast<float>(delta_ns * 1.0e-6);
        }
    }

    void update_vram_stats() noexcept {
        if (allocator_ == VK_NULL_HANDLE) {
            return;
        }
        std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
        vmaGetHeapBudgets(allocator_, budgets.data());
        std::uint64_t used = 0;
        std::uint64_t budget = 0;
        for (const VmaBudget& b : budgets) {
            used += b.usage;
            budget += b.budget;
        }
        stats_.vram_used_bytes = used;
        stats_.vram_budget_bytes = budget;
    }

    bool initialized_ = false;
    SurfaceProvider surface_provider_;
    RendererConfig config_;
    RendererStats stats_;
    OverlayRecordCallback overlay_callback_;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties gpu_props_{};
    bool supports_anisotropy_ = false;
    std::uint32_t graphics_queue_family_ = 0;
    std::uint32_t timestamp_valid_bits_ = 0;
    bool has_portability_subset_ = false;

    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphics_queue_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkQueryPool timestamp_pool_ = VK_NULL_HANDLE;

    VkCommandPool upload_pool_ = VK_NULL_HANDLE;
    VkFence upload_fence_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout frame_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout material_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkSampler default_sampler_ = VK_NULL_HANDLE;
    GpuImage default_albedo_;
    GpuImage default_normal_;
    GpuImage default_mr_;
    MaterialHandle default_material_;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchain_format_ = VK_FORMAT_B8G8R8A8_UNORM;
    bool swapchain_supports_transfer_src_ = false;
    std::filesystem::path pending_capture_path_;
    VkFormat depth_format_ = VK_FORMAT_D32_SFLOAT;
    VkExtent2D swapchain_extent_{0, 0};
    VkSampleCountFlagBits msaa_samples_ = VK_SAMPLE_COUNT_1_BIT;
    std::uint32_t swapchain_min_image_count_ = 2;
    std::uint64_t swapchain_generation_ = 0;
    std::vector<VkImage> swapchain_images_;
    std::vector<VkImageView> swapchain_views_;
    std::vector<VkSemaphore> image_render_finished_;
    GpuImage depth_image_;
    GpuImage msaa_color_;

    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline pbr_pipeline_ = VK_NULL_HANDLE;
    VkPipeline pbr_pipeline_doublesided_ = VK_NULL_HANDLE;

    std::vector<FrameSync> frames_;
    std::uint32_t current_frame_ = 0;

    std::vector<GpuMesh> meshes_;
    std::vector<GpuTexture> textures_;
    std::vector<GpuMaterial> materials_;
    std::vector<std::uint32_t> free_mesh_slots_;
    std::vector<std::uint32_t> free_texture_slots_;
    std::vector<std::uint32_t> free_material_slots_;
};

} // namespace

std::unique_ptr<Renderer> create_renderer() {
    return std::make_unique<VulkanRenderer>();
}

} // namespace vkforge
