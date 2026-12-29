#pragma once

#include "core/app_config.hpp"
#include "core/result.hpp"
#include "math/vk_math.hpp"

#include <volk.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <type_traits>
#include <vector>

namespace aim::renderer {

inline constexpr std::uint32_t kMaxPointLights = 8;
inline constexpr std::uint32_t kSpirvMagic = 0x07230203u;

struct alignas(16) GpuPointLight {
    math::vec4 pos_range{0.0f, 0.0f, 0.0f, 1.0f};
    math::vec4 color_intensity{1.0f, 1.0f, 1.0f, 0.0f};
};

struct alignas(16) GpuFrameUniforms {
    math::mat4 view_proj = math::mat4::identity();
    math::vec4 camera_pos_exposure{0.0f, 0.0f, 0.0f, 1.0f};
    math::vec4 sun_dir_intensity{-0.35f, -0.85f, -0.40f, 2.8f};
    math::vec4 sun_color_point_count{1.0f, 0.98f, 0.95f, 0.0f};
    math::vec4 sky_ambient_encode_srgb{0.18f, 0.21f, 0.27f, 0.0f};
    math::vec4 ground_ambient_fog{0.08f, 0.09f, 0.11f, 0.25f};
    GpuPointLight point_lights[kMaxPointLights]{};
};

struct alignas(16) GpuMaterialUniforms {
    math::vec4 base_color_factor{1.0f, 1.0f, 1.0f, 1.0f};
    math::vec4 emissive_metallic{0.0f, 0.0f, 0.0f, 0.0f};
    // x = roughness, y = procedural_grid flag, z = has_normal_map flag, w = reserved.
    math::vec4 roughness_flags{0.55f, 0.0f, 0.0f, 0.0f};
};

struct alignas(16) DrawPushConstants {
    math::mat4 model = math::mat4::identity();
    math::vec4 tint_color{1.0f, 1.0f, 1.0f, 1.0f};
    // x = flash [0,1], y = health_fraction [0,1], z = highlight_entity_flag, w = rim_strength.
    math::vec4 custom_params{0.0f, 1.0f, 0.0f, 0.0f};
};

static_assert(sizeof(GpuPointLight) == 32 && alignof(GpuPointLight) == 16);
static_assert(sizeof(GpuFrameUniforms) == 400 && alignof(GpuFrameUniforms) == 16);
static_assert(offsetof(GpuFrameUniforms, point_lights) == 144);
static_assert(sizeof(GpuMaterialUniforms) == 48 && alignof(GpuMaterialUniforms) == 16);
static_assert(sizeof(DrawPushConstants) == 96 && alignof(DrawPushConstants) == 16);
static_assert(sizeof(DrawPushConstants) <= 128,
              "Push constants must fit within Vulkan's 128-byte guaranteed minimum limit");
static_assert(std::is_trivially_copyable_v<GpuFrameUniforms> &&
              std::is_standard_layout_v<GpuFrameUniforms>);
static_assert(std::is_trivially_copyable_v<GpuMaterialUniforms> &&
              std::is_standard_layout_v<GpuMaterialUniforms>);
static_assert(std::is_trivially_copyable_v<DrawPushConstants> &&
              std::is_standard_layout_v<DrawPushConstants>);

inline VkPresentModeKHR select_present_mode(PresentMode requested,
                                            std::span<const VkPresentModeKHR> available) noexcept {
    const auto has = [&](VkPresentModeKHR candidate) noexcept {
        return std::find(available.begin(), available.end(), candidate) != available.end();
    };

    switch (requested) {
    case PresentMode::Immediate:
        if (has(VK_PRESENT_MODE_IMMEDIATE_KHR)) {
            return VK_PRESENT_MODE_IMMEDIATE_KHR;
        }
        if (has(VK_PRESENT_MODE_MAILBOX_KHR)) {
            return VK_PRESENT_MODE_MAILBOX_KHR;
        }
        return VK_PRESENT_MODE_FIFO_KHR;
    case PresentMode::Mailbox:
        if (has(VK_PRESENT_MODE_MAILBOX_KHR)) {
            return VK_PRESENT_MODE_MAILBOX_KHR;
        }
        if (has(VK_PRESENT_MODE_IMMEDIATE_KHR)) {
            return VK_PRESENT_MODE_IMMEDIATE_KHR;
        }
        return VK_PRESENT_MODE_FIFO_KHR;
    case PresentMode::Fifo:
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

constexpr PresentMode to_core_present_mode(VkPresentModeKHR mode) noexcept {
    switch (mode) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR:
        return PresentMode::Immediate;
    case VK_PRESENT_MODE_MAILBOX_KHR:
        return PresentMode::Mailbox;
    default:
        return PresentMode::Fifo;
    }
}

constexpr VkSampleCountFlagBits clamp_msaa_samples(std::uint32_t requested,
                                                   VkSampleCountFlags supported) noexcept {
    if (requested >= 8 && (supported & VK_SAMPLE_COUNT_8_BIT) != 0) {
        return VK_SAMPLE_COUNT_8_BIT;
    }
    if (requested >= 4 && (supported & VK_SAMPLE_COUNT_4_BIT) != 0) {
        return VK_SAMPLE_COUNT_4_BIT;
    }
    if (requested >= 2 && (supported & VK_SAMPLE_COUNT_2_BIT) != 0) {
        return VK_SAMPLE_COUNT_2_BIT;
    }
    return VK_SAMPLE_COUNT_1_BIT;
}

constexpr bool is_srgb_format(VkFormat fmt) noexcept {
    return fmt == VK_FORMAT_B8G8R8A8_SRGB || fmt == VK_FORMAT_R8G8B8A8_SRGB ||
           fmt == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
}

inline Result<std::vector<std::uint32_t>> load_spirv_words(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return Result<std::vector<std::uint32_t>>(ErrorCode::NotFound,
                                                  "SPIR-V file not found: " + path.string());
    }
    const std::streamsize byte_size = file.tellg();
    if (byte_size <= 0 || (byte_size % 4) != 0) {
        return Result<std::vector<std::uint32_t>>(ErrorCode::ValidationFailed,
                                                  "Invalid SPIR-V byte size: " + path.string());
    }

    std::vector<std::uint32_t> words(static_cast<std::size_t>(byte_size) / 4);
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(words.data()), byte_size)) {
        return Result<std::vector<std::uint32_t>>(ErrorCode::IoError,
                                                  "Failed to read SPIR-V file: " + path.string());
    }
    if (words[0] != kSpirvMagic) {
        return Result<std::vector<std::uint32_t>>(
            ErrorCode::ValidationFailed, "Invalid SPIR-V magic header in: " + path.string());
    }
    return words;
}

} // namespace aim::renderer
