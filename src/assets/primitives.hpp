#pragma once

#include "core/i_assets.hpp"

namespace aim::assets {

[[nodiscard]] MeshData make_sphere(float radius, std::uint32_t stacks, std::uint32_t slices);
[[nodiscard]] MeshData make_capsule(float radius, float half_height, std::uint32_t stacks,
                                    std::uint32_t slices);
[[nodiscard]] MeshData make_box(const math::vec3& half_extents);
[[nodiscard]] ModelAsset make_arena_room(const math::vec3& half_extents);
[[nodiscard]] CollisionMesh make_collision_mesh(const MeshData& mesh);
[[nodiscard]] math::AABB compute_mesh_bounds(const std::vector<VertexPbr>& vertices) noexcept;
void compute_fallback_tangent(const math::vec3& normal, float out_tangent[4]) noexcept;

} // namespace aim::assets
