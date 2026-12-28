#pragma once

#include "math/vk_math.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace aim {

template <typename Tag> struct Handle {
    static constexpr std::uint32_t kInvalid = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t value = kInvalid;

    constexpr bool valid() const noexcept { return value != kInvalid; }
    constexpr explicit operator bool() const noexcept { return valid(); }
    constexpr bool operator==(const Handle&) const noexcept = default;
};

struct MeshTag {};
struct MaterialTag {};
struct TextureTag {};
struct SoundTag {};
struct TargetTag {};

using MeshHandle = Handle<MeshTag>;
using MaterialHandle = Handle<MaterialTag>;
using TextureHandle = Handle<TextureTag>;
using SoundHandle = Handle<SoundTag>;
using TargetId = Handle<TargetTag>;

struct Extent2D {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    constexpr bool valid() const noexcept { return width > 0 && height > 0; }
    constexpr float aspect_ratio() const noexcept {
        return height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
    }
    constexpr bool operator==(const Extent2D&) const noexcept = default;
};

struct FrameTiming {
    double dt_seconds = 0.0;
    double elapsed_seconds = 0.0;
    std::uint64_t frame_index = 0;
    std::uint64_t timestamp_ns = 0;
    float fps_instant = 0.0f;
    float frame_time_ms = 0.0f;
};

struct Transform {
    math::vec3 position{0.0f, 0.0f, 0.0f};
    math::quat rotation = math::quat::identity();
    math::vec3 scale{1.0f, 1.0f, 1.0f};

    [[nodiscard]] math::mat4 to_matrix() const noexcept {
        return math::mat4::trs(position, rotation, scale);
    }
};

struct CameraState {
    math::vec3 position{0.0f, 1.7f, 8.0f};
    float yaw_rad = 0.0f;
    float pitch_rad = 0.0f;
    float vertical_fov_rad = math::radians(70.5328f);
    float aspect_ratio = 16.0f / 9.0f;
    float near_z = 0.05f;

    // Right-handed FPS camera basis: yaw=0, pitch=0 looks down -Z with +X right and +Y up.
    [[nodiscard]] math::vec3 forward() const noexcept {
        const float cy = std::cos(yaw_rad);
        const float sy = std::sin(yaw_rad);
        const float cp = std::cos(pitch_rad);
        const float sp = std::sin(pitch_rad);
        return math::normalize({-sy * cp, sp, -cy * cp});
    }

    [[nodiscard]] math::vec3 right() const noexcept {
        return {std::cos(yaw_rad), 0.0f, -std::sin(yaw_rad)};
    }

    [[nodiscard]] math::vec3 up() const noexcept { return math::cross(right(), forward()); }

    [[nodiscard]] math::quat orientation() const noexcept {
        return math::quat::from_euler_yxz(yaw_rad, pitch_rad, 0.0f);
    }

    [[nodiscard]] math::Ray aim_ray() const noexcept { return {position, forward()}; }

    [[nodiscard]] math::mat4 view_matrix() const noexcept {
        return math::mat4::look_at(position, position + forward(), {0.0f, 1.0f, 0.0f});
    }

    [[nodiscard]] math::mat4 proj_matrix_infinite_reverse_z() const noexcept {
        return math::mat4::perspective_infinite_reverse_z_vk(vertical_fov_rad, aspect_ratio,
                                                             near_z);
    }
};

enum class HitShapeType : std::uint8_t {
    Sphere = 0,
    Capsule,
    Mesh,
};

struct CollisionMesh {
    std::vector<math::vec3> positions;
    std::vector<std::uint32_t> indices;
    math::AABB local_bounds = math::AABB::empty();
};

} // namespace aim
