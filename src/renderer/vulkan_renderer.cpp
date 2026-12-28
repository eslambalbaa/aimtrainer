#include "core/i_renderer.hpp"

#include "gpu_types.hpp"
#include "vk_raii.hpp"

#include <vk_mem_alloc.h>
#include <volk.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aim {
namespace {

using renderer::DrawPushConstants;
using renderer::GpuBuffer;
using renderer::GpuFrameUniforms;
using renderer::GpuImage;
using renderer::GpuMaterialUniforms;
using renderer::ScopedShaderModule;

inline constexpr std::uint32_t kMaxMaterialSets = 256;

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
                        VkImageLayout old_layout, VkImageLayout new_layout) noexcept {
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
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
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
    bool alive = false;
};

struct FrameSync {
    VkCommandPool command_pool = VK_NULL_HANDLE;
    VkCommandBuffer command_buffer = VK_NULL_HANDLE;
    VkSemaphore image_available = VK_NULL_HANDLE;
    VkFence in_flight = VK_NULL_HANDLE;
    GpuBuffer frame_ubo;
    VkDescriptorSet frame_set = VK_NULL_HANDLE;
    bool timestamp_written = false;
};

class VulkanRenderer final : public IRenderer {
public:
    ~VulkanRenderer() override { shutdown(); }

    Status initialize(IPlatform& platform, const RendererConfig& config) override {
        if (initialized_) {
            return Status::ok_status();
        }
        platform_ = &platform;
        config_ = config;
        config_.frames_in_flight = std::clamp(config_.frames_in_flight, 1u, 3u);

        if (volkInitialize() != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError,
                                 "volkInitialize failed: Vulkan loader unavailable");
        }

        if (Status st = create_instance(platform); !st.ok()) {
            shutdown();
            return st;
        }
        if (Status st = create_surface(platform); !st.ok()) {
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
        if (Status st = create_swapchain(platform.framebuffer_extent()); !st.ok()) {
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

        ui_record_callback_ = nullptr;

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
        platform_ = nullptr;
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
            static_cast<VkDeviceSize>(mesh.vertices.size()) * sizeof(VertexPbr);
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

        const auto handle_idx = static_cast<std::uint32_t>(meshes_.size());
        meshes_.push_back(std::move(gpu_mesh));
        return MeshHandle{handle_idx};
    }

    void destroy_mesh(MeshHandle handle) override {
        if (!handle.valid() || handle.value >= meshes_.size()) {
            return;
        }
        wait_idle();
        meshes_[handle.value].vertex_buffer.reset();
        meshes_[handle.value].index_buffer.reset();
        meshes_[handle.value].index_count = 0;
        meshes_[handle.value].alive = false;
    }

    Result<TextureHandle> upload_texture(const TextureData& texture) override {
        if (!initialized_) {
            return Result<TextureHandle>(ErrorCode::GraphicsError, "Renderer not initialized");
        }
        if (texture.width == 0u || texture.height == 0u || texture.pixels.empty()) {
            return Result<TextureHandle>(ErrorCode::InvalidArgument, "Invalid texture dimensions");
        }
        const std::uint64_t pixel_count =
            static_cast<std::uint64_t>(texture.width) * static_cast<std::uint64_t>(texture.height);
        if (pixel_count > (static_cast<std::uint64_t>(SIZE_MAX) / 4ull)) {
            return Result<TextureHandle>(ErrorCode::InvalidArgument,
                                         "Texture dimensions overflow RGBA8 byte size");
        }
        const std::size_t expected_bytes = static_cast<std::size_t>(pixel_count * 4ull);
        if (texture.pixels.size() < expected_bytes) {
            return Result<TextureHandle>(ErrorCode::InvalidArgument,
                                         "Texture pixel buffer smaller than width * height * 4");
        }
        const VkFormat fmt = texture.srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
        auto img = upload_rgba8_image(texture.width, texture.height, texture.pixels.data(),
                                      expected_bytes, fmt);
        if (!img.ok()) {
            return Result<TextureHandle>(img.error());
        }

        GpuTexture gpu_tex;
        gpu_tex.image = std::move(img).value();
        gpu_tex.alive = true;

        const auto idx = static_cast<std::uint32_t>(textures_.size());
        textures_.push_back(std::move(gpu_tex));
        return TextureHandle{idx};
    }

    void destroy_texture(TextureHandle handle) override {
        if (!handle.valid() || handle.value >= textures_.size()) {
            return;
        }
        wait_idle();
        textures_[handle.value].image.reset();
        textures_[handle.value].alive = false;
    }

    Result<MaterialHandle> create_material(const MaterialData& material, TextureHandle albedo,
                                           TextureHandle normal,
                                           TextureHandle metallic_roughness) override {
        if (!initialized_) {
            return Result<MaterialHandle>(ErrorCode::GraphicsError, "Renderer not initialized");
        }

        GpuMaterialUniforms ubo{};
        ubo.base_color_factor = material.base_color_factor;
        ubo.emissive_metallic = {material.emissive_factor, material.metallic_factor};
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
        mat.alive = true;

        const auto idx = static_cast<std::uint32_t>(materials_.size());
        materials_.push_back(std::move(mat));
        return MaterialHandle{idx};
    }

    void destroy_material(MaterialHandle handle) override {
        if (!handle.valid() || handle.value >= materials_.size()) {
            return;
        }
        wait_idle();
        if (materials_[handle.value].descriptor_set != VK_NULL_HANDLE) {
            vkFreeDescriptorSets(device_, descriptor_pool_, 1,
                                 &materials_[handle.value].descriptor_set);
            materials_[handle.value].descriptor_set = VK_NULL_HANDLE;
        }
        materials_[handle.value].uniform_buffer.reset();
        materials_[handle.value].alive = false;
    }

    [[nodiscard]] UiVulkanContext ui_vulkan_context() const override {
        UiVulkanContext ctx;
        ctx.instance = instance_;
        ctx.physical_device = physical_device_;
        ctx.device = device_;
        ctx.graphics_queue = graphics_queue_;
        ctx.graphics_queue_family = graphics_queue_family_;
        ctx.min_image_count = swapchain_min_image_count_;
        ctx.image_count = static_cast<std::uint32_t>(swapchain_images_.size());
        ctx.swapchain_vk_format = static_cast<std::uint32_t>(swapchain_format_);
        // UI renders directly into the 1x resolved swapchain image.
        ctx.msaa_samples = 1;
        return ctx;
    }

    [[nodiscard]] std::uint64_t swapchain_generation() const override {
        return swapchain_generation_;
    }

    void set_ui_record_callback(UiRecordCallback callback) override {
        ui_record_callback_ = std::move(callback);
    }

    Status render_frame(const SceneFrame& frame) override {
        if (!initialized_) {
            return Status::error(ErrorCode::GraphicsError, "Renderer not initialized");
        }
        if (platform_ != nullptr && platform_->is_minimized()) {
            return Status::ok_status();
        }
        if (swapchain_ == VK_NULL_HANDLE || swapchain_extent_.width == 0u ||
            swapchain_extent_.height == 0u) {
            return Status::ok_status();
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
            if (platform_ != nullptr) {
                return recreate_swapchain(platform_->framebuffer_extent());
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

        // Transition swapchain, optional MSAA color, and Reverse-Z depth images.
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
        const bool has_viewmodel = !frame.viewmodel_instances.empty();

        // Pass 1: Main 3D PBR Scene (Reverse-Z depth clear = 0.0f).
        begin_scene_rendering(cmd, swapchain_views_[img_idx], frame.lighting.clear_color, true,
                              !has_viewmodel);
        bind_pbr_state(cmd, fs.frame_set);
        record_instance_list(cmd, frame.opaque_instances, false, draw_calls, triangles);
        record_instance_list(cmd, frame.target_instances, true, draw_calls, triangles);
        vkCmdEndRendering(cmd);

        // Pass 2: Optional Viewmodel pass with cleared depth and preserved color.
        if (has_viewmodel) {
            begin_scene_rendering(cmd, swapchain_views_[img_idx], frame.lighting.clear_color, false,
                                  true);
            bind_pbr_state(cmd, fs.frame_set);
            record_instance_list(cmd, frame.viewmodel_instances, false, draw_calls, triangles);
            vkCmdEndRendering(cmd);
        }

        // Pass 3: 1x UI Overlay on resolved swapchain image.
        if (ui_record_callback_) {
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
            ui_record_callback_(static_cast<void*>(cmd));
            vkCmdEndRendering(cmd);
        }

        if (timestamp_pool_ != VK_NULL_HANDLE) {
            const std::uint32_t q_end = current_frame_ * 2u + 1u;
            vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestamp_pool_,
                                 q_end);
        }

        cmd_image_barrier2(
            cmd, swapchain_images_[img_idx], VK_IMAGE_ASPECT_COLOR_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

        if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "vkEndCommandBuffer failed");
        }

        // Reset the fence immediately before submit so any earlier command recording error leaves
        // the fence signaled instead of deadlocking the next frame.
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
            if (platform_ != nullptr) {
                (void)recreate_swapchain(platform_->framebuffer_extent());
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
        ++frame_counter_;
        return Status::ok_status();
    }

    [[nodiscard]] RendererStats stats() const override { return stats_; }

private:
    Status create_instance(IPlatform& platform) {
        std::uint32_t ext_count = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, nullptr);
        std::vector<VkExtensionProperties> available_exts(ext_count);
        vkEnumerateInstanceExtensionProperties(nullptr, &ext_count, available_exts.data());

        std::vector<std::string> ext_names = platform.required_vulkan_instance_extensions();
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
        app_info.pApplicationName = "aimtrainer";
        app_info.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
        app_info.pEngineName = "aimtrainer";
        app_info.engineVersion = VK_MAKE_VERSION(0, 1, 0);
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

    Status create_surface(IPlatform& platform) {
        void* raw_surface = nullptr;
        Status st = platform.create_vulkan_surface(instance_, &raw_surface);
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
        msaa_samples_ = renderer::clamp_msaa_samples(config_.msaa_samples, sample_mask);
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

        const std::array<VkDescriptorPoolSize, 2> pool_sizes{{
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kMaxMaterialSets + 8u},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxMaterialSets * 3u},
        }};
        VkDescriptorPoolCreateInfo pool_ci{};
        pool_ci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_ci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_ci.maxSets = kMaxMaterialSets + 8u;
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
        sci.maxLod = 1.0f;
        if (vkCreateSampler(device_, &sci, nullptr, &default_sampler_) != VK_SUCCESS) {
            return Status::error(ErrorCode::GraphicsError, "Failed to create default sampler");
        }

        const std::array<std::uint8_t, 4> white_px{255, 255, 255, 255};
        const std::array<std::uint8_t, 4> flat_normal_px{128, 128, 255, 255};
        auto alb =
            upload_rgba8_image(1, 1, white_px.data(), white_px.size(), VK_FORMAT_R8G8B8A8_SRGB);
        if (!alb.ok()) {
            return Status::error(alb.error().code, alb.error().message);
        }
        default_albedo_ = std::move(alb).value();

        auto nrm = upload_rgba8_image(1, 1, flat_normal_px.data(), flat_normal_px.size(),
                                      VK_FORMAT_R8G8B8A8_UNORM);
        if (!nrm.ok()) {
            return Status::error(nrm.error().code, nrm.error().message);
        }
        default_normal_ = std::move(nrm).value();

        auto mr =
            upload_rgba8_image(1, 1, white_px.data(), white_px.size(), VK_FORMAT_R8G8B8A8_UNORM);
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

        VkSurfaceFormatKHR chosen_fmt = formats[0];
        for (const VkSurfaceFormatKHR& f : formats) {
            if ((f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) &&
                f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen_fmt = f;
                break;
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
        const VkPresentModeKHR chosen_pm =
            renderer::select_present_mode(config_.present_mode, modes);
        stats_.active_present_mode = renderer::to_core_present_mode(chosen_pm);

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

        VkSwapchainCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        sci.surface = surface_;
        sci.minImageCount = img_count;
        sci.imageFormat = chosen_fmt.format;
        sci.imageColorSpace = chosen_fmt.colorSpace;
        sci.imageExtent = swapchain_extent_;
        sci.imageArrayLayers = 1;
        sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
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

        auto depth = create_attachment_image(swapchain_extent_, depth_format_, msaa_samples_,
                                             VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                                             VK_IMAGE_ASPECT_DEPTH_BIT);
        if (!depth.ok()) {
            return Status::error(depth.error().code, depth.error().message);
        }
        depth_image_ = std::move(depth).value();

        if (msaa_samples_ > VK_SAMPLE_COUNT_1_BIT) {
            auto msaa = create_attachment_image(swapchain_extent_, swapchain_format_, msaa_samples_,
                                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                                    VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                                                VK_IMAGE_ASPECT_COLOR_BIT);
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

            auto ubo = create_host_visible_buffer(sizeof(GpuFrameUniforms),
                                                  VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
            if (!ubo.ok()) {
                return Status::error(ubo.error().code, ubo.error().message);
            }
            fs.frame_ubo = std::move(ubo).value();

            VkDescriptorSetAllocateInfo dsai{};
            dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            dsai.descriptorPool = descriptor_pool_;
            dsai.descriptorSetCount = 1;
            dsai.pSetLayouts = &frame_set_layout_;
            if (vkAllocateDescriptorSets(device_, &dsai, &fs.frame_set) != VK_SUCCESS) {
                return Status::error(ErrorCode::GraphicsError,
                                     "Failed to allocate frame descriptor set");
            }

            VkDescriptorBufferInfo bi{};
            bi.buffer = fs.frame_ubo.handle();
            bi.offset = 0;
            bi.range = sizeof(GpuFrameUniforms);

            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = fs.frame_set;
            write.dstBinding = 0;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write.pBufferInfo = &bi;
            vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        }
        return Status::ok_status();
    }

    void destroy_frame_resources() noexcept {
        for (FrameSync& fs : frames_) {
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
        auto words = renderer::load_spirv_words(path);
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
        binding.stride = sizeof(VertexPbr);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        const std::array<VkVertexInputAttributeDescription, 4> attrs{{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(VertexPbr, position)},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(VertexPbr, normal)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(VertexPbr, tangent)},
            {3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(VertexPbr, uv)},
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

        // Y-down projection in vk_math.hpp flips CCW world triangles to CW in framebuffer space.
        VkPipelineRasterizationStateCreateInfo rs{};
        rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_BACK_BIT;
        rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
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

    Result<GpuImage> create_attachment_image(VkExtent2D extent, VkFormat format,
                                             VkSampleCountFlagBits samples, VkImageUsageFlags usage,
                                             VkImageAspectFlags aspect) {
        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = format;
        ici.extent = {extent.width, extent.height, 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = samples;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = usage;

        VmaAllocationCreateInfo aci{};
        aci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

        VkImage img = VK_NULL_HANDLE;
        VmaAllocation alloc = VK_NULL_HANDLE;
        if (vmaCreateImage(allocator_, &ici, &aci, &img, &alloc, nullptr) != VK_SUCCESS) {
            return Result<GpuImage>(ErrorCode::OutOfMemory, "Failed to allocate attachment image");
        }

        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = img;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = format;
        vci.subresourceRange.aspectMask = aspect;
        vci.subresourceRange.levelCount = 1;
        vci.subresourceRange.layerCount = 1;

        VkImageView view = VK_NULL_HANDLE;
        if (vkCreateImageView(device_, &vci, nullptr, &view) != VK_SUCCESS) {
            vmaDestroyImage(allocator_, img, alloc);
            return Result<GpuImage>(ErrorCode::GraphicsError, "Failed to create attachment view");
        }
        return GpuImage(device_, allocator_, img, alloc, view, format, extent);
    }

    Result<GpuImage> upload_rgba8_image(std::uint32_t width, std::uint32_t height,
                                        const std::uint8_t* pixels, std::size_t byte_count,
                                        VkFormat format) {
        auto staging = create_host_visible_buffer(static_cast<VkDeviceSize>(byte_count),
                                                  VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        if (!staging.ok()) {
            return Result<GpuImage>(staging.error());
        }
        std::memcpy(staging.value().mapped(), pixels, byte_count);

        auto image =
            create_attachment_image({width, height}, format, VK_SAMPLE_COUNT_1_BIT,
                                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                    VK_IMAGE_ASPECT_COLOR_BIT);
        if (!image.ok()) {
            return image;
        }

        Status st = submit_immediate([&](VkCommandBuffer cmd) {
            cmd_image_barrier2(cmd, image.value().handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                               VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_2_COPY_BIT,
                               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

            VkBufferImageCopy region{};
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.layerCount = 1;
            region.imageExtent = {width, height, 1};
            vkCmdCopyBufferToImage(cmd, staging.value().handle(), image.value().handle(),
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

            cmd_image_barrier2(
                cmd, image.value().handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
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

    void update_frame_uniforms(FrameSync& fs, const SceneFrame& frame) const noexcept {
        math::mat4 proj = frame.camera.proj_matrix_infinite_reverse_z();
        if (frame.enable_taa_jitter) {
            const math::vec2 jitter =
                math::taa_jitter_ndc(static_cast<std::uint32_t>(frame_counter_),
                                     swapchain_extent_.width, swapchain_extent_.height);
            proj = math::apply_taa_jitter_vk(proj, jitter);
        }

        GpuFrameUniforms ubo{};
        ubo.view_proj = proj * frame.camera.view_matrix();
        ubo.camera_pos_exposure = {frame.camera.position, frame.lighting.exposure};
        ubo.sun_dir_intensity = {
            math::safe_normalize(frame.lighting.sun.direction, {0.0f, -1.0f, 0.0f}),
            frame.lighting.sun.intensity};

        const std::uint32_t light_count = static_cast<std::uint32_t>(
            std::min<std::size_t>(frame.lighting.point_lights.size(), renderer::kMaxPointLights));
        ubo.sun_color_point_count = {frame.lighting.sun.color, static_cast<float>(light_count)};
        ubo.sky_ambient_encode_srgb = {frame.lighting.sky_ambient,
                                       renderer::is_srgb_format(swapchain_format_) ? 0.0f : 1.0f};
        ubo.ground_ambient = {frame.lighting.ground_ambient, 0.0f};

        for (std::uint32_t i = 0; i < light_count; ++i) {
            const PointLight& pl = frame.lighting.point_lights[i];
            ubo.point_lights[i].pos_range = {pl.position, pl.range};
            ubo.point_lights[i].color_intensity = {pl.color, pl.intensity};
        }
        std::memcpy(fs.frame_ubo.mapped(), &ubo, sizeof(ubo));
    }

    void begin_scene_rendering(VkCommandBuffer cmd, VkImageView swapchain_view,
                               const math::vec4& clear_color, bool clear_color_buf,
                               bool resolve_now) const noexcept {
        VkRenderingAttachmentInfo color_att{};
        color_att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color_att.loadOp =
            clear_color_buf ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        color_att.clearValue.color.float32[0] = clear_color.x;
        color_att.clearValue.color.float32[1] = clear_color.y;
        color_att.clearValue.color.float32[2] = clear_color.z;
        color_att.clearValue.color.float32[3] = clear_color.w;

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

        // Reverse-Z depth clears to 0.0f (infinity).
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

    void record_instance_list(VkCommandBuffer cmd, const std::vector<RenderInstance>& instances,
                              bool is_target, std::uint32_t& draw_calls,
                              std::uint32_t& triangles) const noexcept {
        VkDescriptorSet bound_mat = VK_NULL_HANDLE;
        for (const RenderInstance& inst : instances) {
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
            const VkDescriptorSet mat_set = materials_[mat_h.value].descriptor_set;
            if (mat_set != bound_mat) {
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 1,
                                        1, &mat_set, 0, nullptr);
                bound_mat = mat_set;
            }

            DrawPushConstants pc{};
            pc.model = inst.model_matrix;
            pc.tint_color = inst.tint_color;
            pc.hit_flash_hp = {inst.hit_flash, inst.health_fraction, is_target ? 1.0f : 0.0f, 0.0f};
            vkCmdPushConstants(cmd, pipeline_layout_,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(DrawPushConstants), &pc);

            const VkBuffer vb = mesh.vertex_buffer.handle();
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &offset);
            vkCmdBindIndexBuffer(cmd, mesh.index_buffer.handle(), 0, VK_INDEX_TYPE_UINT32);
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
    IPlatform* platform_ = nullptr;
    RendererConfig config_;
    RendererStats stats_;
    UiRecordCallback ui_record_callback_;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties gpu_props_{};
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
    VkFormat swapchain_format_ = VK_FORMAT_B8G8R8A8_SRGB;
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

    std::vector<FrameSync> frames_;
    std::uint32_t current_frame_ = 0;
    std::uint64_t frame_counter_ = 0;

    std::vector<GpuMesh> meshes_;
    std::vector<GpuTexture> textures_;
    std::vector<GpuMaterial> materials_;
};

} // namespace

std::unique_ptr<IRenderer> create_renderer() {
    return std::make_unique<VulkanRenderer>();
}

} // namespace aim
