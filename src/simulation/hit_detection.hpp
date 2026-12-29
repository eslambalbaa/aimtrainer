#pragma once

#include "core/i_simulation.hpp"
#include "core/target_geometry.hpp"
#include "core/types.hpp"
#include "math/vk_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>

namespace aim::sim {

struct RegisteredMesh {
    MeshHandle visual_mesh;
    CollisionMesh collision;
};

struct TargetHitResult {
    std::size_t index = 0;
    TargetId target_id;
    float distance = 0.0f;
    math::vec3 world_pos{};
};

inline bool intersect_target_mesh(const math::Ray& world_ray, const Transform& transform,
                                  const CollisionMesh& mesh, float& out_world_t) noexcept {
    if (mesh.indices.size() < 3 || mesh.positions.empty()) {
        return false;
    }

    const math::mat4 model = transform.to_matrix();
    math::mat4 inv_model;
    if (!math::try_inverse(model, inv_model)) {
        return false;
    }

    const math::vec3 local_origin = math::transform_point(inv_model, world_ray.origin);
    const math::vec3 local_dir_raw = math::transform_direction(inv_model, world_ray.direction);
    const float local_dir_len = math::length(local_dir_raw);
    if (local_dir_len <= math::kEpsilon) {
        return false;
    }

    const math::Ray local_ray{local_origin, local_dir_raw / local_dir_len};

    if (mesh.local_bounds.valid()) {
        float box_tmin = 0.0f;
        float box_tmax = 0.0f;
        if (!math::intersect_ray_aabb(local_ray, mesh.local_bounds, box_tmin, box_tmax)) {
            return false;
        }
    }

    bool hit = false;
    float best_local_t = std::numeric_limits<float>::max();
    const std::size_t tri_count = mesh.indices.size() / 3;
    for (std::size_t i = 0; i < tri_count; ++i) {
        const std::uint32_t i0 = mesh.indices[i * 3 + 0];
        const std::uint32_t i1 = mesh.indices[i * 3 + 1];
        const std::uint32_t i2 = mesh.indices[i * 3 + 2];
        if (i0 >= mesh.positions.size() || i1 >= mesh.positions.size() ||
            i2 >= mesh.positions.size()) {
            continue;
        }
        float tri_t = 0.0f;
        float u = 0.0f;
        float v = 0.0f;
        if (math::intersect_ray_triangle(local_ray, mesh.positions[i0], mesh.positions[i1],
                                         mesh.positions[i2], tri_t, u, v, false) &&
            tri_t < best_local_t) {
            best_local_t = tri_t;
            hit = true;
        }
    }

    if (!hit) {
        return false;
    }

    // Convert local intersection point back to world space so non-uniform scale preserves exact
    // Euclidean distance along the world ray.
    const math::vec3 world_hit = math::transform_point(model, local_ray.at(best_local_t));
    out_world_t = math::distance(world_ray.origin, world_hit);
    return true;
}

inline bool intersect_target(const math::Ray& ray, const TargetSnapshot& target,
                             const std::string& mesh_asset_key,
                             const std::unordered_map<std::string, RegisteredMesh>& mesh_table,
                             float& out_t) noexcept {
    const float sx = std::fabs(target.transform.scale.x);
    const float sy = std::fabs(target.transform.scale.y);
    const float sz = std::fabs(target.transform.scale.z);
    const float max_scale = std::max({sx, sy, sz});

    switch (target.shape) {
    case HitShapeType::Sphere:
        return math::intersect_ray_sphere(
            ray, math::Sphere{target.transform.position, target.radius * max_scale}, out_t);

    case HitShapeType::Capsule: {
        const math::mat4 model = target.transform.to_matrix();
        if (target.headshot_only) {
            const math::vec3 head_center = math::transform_point(
                model, {0.0f, headshot_local_y_offset(target.half_height, target.radius), 0.0f});
            const float head_radius =
                headshot_local_radius(target.half_height, target.radius) * std::max(sx, sz);
            return math::intersect_ray_sphere(ray, math::Sphere{head_center, head_radius}, out_t);
        }
        const math::vec3 a = math::transform_point(model, {0.0f, -target.half_height, 0.0f});
        const math::vec3 b = math::transform_point(model, {0.0f, target.half_height, 0.0f});
        const float radial_scale = std::max(sx, sz);
        return math::intersect_ray_capsule(ray, math::Capsule{a, b, target.radius * radial_scale},
                                           out_t);
    }

    case HitShapeType::Mesh: {
        if (const auto it = mesh_table.find(mesh_asset_key);
            it != mesh_table.end() && !it->second.collision.indices.empty()) {
            return intersect_target_mesh(ray, target.transform, it->second.collision, out_t);
        }
        return math::intersect_ray_sphere(
            ray, math::Sphere{target.transform.position, target.radius * max_scale}, out_t);
    }
    }
    return false;
}

inline std::optional<TargetHitResult>
raycast_targets(const math::Ray& ray, std::span<const TargetSnapshot> snapshots,
                std::span<const std::string> mesh_asset_keys,
                const std::unordered_map<std::string, RegisteredMesh>& mesh_table) noexcept {
    std::optional<TargetHitResult> nearest;
    float best_t = std::numeric_limits<float>::max();
    const std::size_t count = std::min(snapshots.size(), mesh_asset_keys.size());

    for (std::size_t i = 0; i < count; ++i) {
        float hit_t = 0.0f;
        if (intersect_target(ray, snapshots[i], mesh_asset_keys[i], mesh_table, hit_t) &&
            hit_t >= 0.0f && hit_t < best_t) {
            best_t = hit_t;
            nearest = TargetHitResult{i, snapshots[i].id, hit_t, ray.at(hit_t)};
        }
    }
    return nearest;
}

} // namespace aim::sim
