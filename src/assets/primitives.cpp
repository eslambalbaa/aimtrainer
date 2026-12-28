#include "primitives.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace aim::assets {

namespace {

void set_tangent(VertexPbr& v, const math::vec3& t, float handedness = 1.0f) noexcept {
    const math::vec3 n = math::safe_normalize(v.normal, {0.0f, 1.0f, 0.0f});
    const math::vec3 ortho = t - n * math::dot(n, t);
    const float len = math::length(ortho);
    if (len > math::kEpsilon) {
        const math::vec3 unit_t = ortho / len;
        v.tangent[0] = unit_t.x;
        v.tangent[1] = unit_t.y;
        v.tangent[2] = unit_t.z;
        v.tangent[3] = handedness;
    } else {
        compute_fallback_tangent(n, v.tangent);
    }
}

void push_quad(MeshData& mesh, const math::vec3& p0, const math::vec3& p1, const math::vec3& p2,
               const math::vec3& p3, const math::vec3& normal, const math::vec3& tangent,
               const math::vec2& uv0, const math::vec2& uv1, const math::vec2& uv2,
               const math::vec2& uv3) {
    const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
    const math::vec3 positions[4]{p0, p1, p2, p3};
    const math::vec2 uvs[4]{uv0, uv1, uv2, uv3};
    for (int i = 0; i < 4; ++i) {
        VertexPbr v;
        v.position = positions[i];
        v.normal = normal;
        v.uv = uvs[i];
        set_tangent(v, tangent, 1.0f);
        mesh.vertices.push_back(v);
    }
    mesh.indices.push_back(base + 0u);
    mesh.indices.push_back(base + 1u);
    mesh.indices.push_back(base + 2u);
    mesh.indices.push_back(base + 0u);
    mesh.indices.push_back(base + 2u);
    mesh.indices.push_back(base + 3u);
}

void append_ring_indices(std::vector<std::uint32_t>& indices, std::uint32_t ring_idx,
                         std::uint32_t ring_count, std::uint32_t slices, bool skip_top_degenerate,
                         bool skip_bottom_degenerate) {
    const std::uint32_t stride = slices + 1u;
    const std::uint32_t row_a = ring_idx * stride;
    const std::uint32_t row_b = (ring_idx + 1u) * stride;

    for (std::uint32_t j = 0; j < slices; ++j) {
        const std::uint32_t a = row_a + j;
        const std::uint32_t b = row_b + j;
        const std::uint32_t c = row_b + j + 1u;
        const std::uint32_t d = row_a + j + 1u;

        // With theta increasing from +X toward +Z and phi from +Y toward -Y,
        // (dP/dtheta) x (dP/dphi) points outward, so (a, d, c) and (a, c, b) are CCW.
        if (!(skip_top_degenerate && ring_idx == 0u)) {
            indices.push_back(a);
            indices.push_back(d);
            indices.push_back(c);
        }
        if (!(skip_bottom_degenerate && ring_idx + 2u == ring_count)) {
            indices.push_back(a);
            indices.push_back(c);
            indices.push_back(b);
        }
    }
}

void push_latitude_ring(std::vector<VertexPbr>& vertices, float radius, float y_center, float phi,
                        float v_coord, std::uint32_t slices) {
    const float sin_phi = std::sin(phi);
    const float cos_phi = std::cos(phi);
    const float y = y_center + radius * cos_phi;

    for (std::uint32_t j = 0; j <= slices; ++j) {
        const float u = static_cast<float>(j) / static_cast<float>(slices);
        const float theta = math::kTwoPi * u;
        const float sin_theta = std::sin(theta);
        const float cos_theta = std::cos(theta);

        const math::vec3 normal{sin_phi * cos_theta, cos_phi, sin_phi * sin_theta};
        VertexPbr v;
        v.position = {radius * sin_phi * cos_theta, y, radius * sin_phi * sin_theta};
        v.normal = math::safe_normalize(normal, {0.0f, cos_phi >= 0.0f ? 1.0f : -1.0f, 0.0f});
        v.uv = {u, v_coord};
        v.tangent[0] = -sin_theta;
        v.tangent[1] = 0.0f;
        v.tangent[2] = cos_theta;
        v.tangent[3] = 1.0f;
        vertices.push_back(v);
    }
}

} // namespace

void compute_fallback_tangent(const math::vec3& normal, float out_tangent[4]) noexcept {
    const math::vec3 n = math::safe_normalize(normal, {0.0f, 1.0f, 0.0f});
    const math::vec3 ref =
        std::fabs(n.y) < 0.99f ? math::vec3{0.0f, 1.0f, 0.0f} : math::vec3{1.0f, 0.0f, 0.0f};
    const math::vec3 t = math::safe_normalize(math::cross(ref, n), {1.0f, 0.0f, 0.0f});
    out_tangent[0] = t.x;
    out_tangent[1] = t.y;
    out_tangent[2] = t.z;
    out_tangent[3] = 1.0f;
}

math::AABB compute_mesh_bounds(const std::vector<VertexPbr>& vertices) noexcept {
    math::AABB bounds = math::AABB::empty();
    for (const VertexPbr& v : vertices) {
        bounds.expand(v.position);
    }
    return bounds;
}

MeshData make_sphere(float radius, std::uint32_t stacks, std::uint32_t slices) {
    const float safe_radius = std::max(radius, math::kEpsilon);
    const std::uint32_t safe_stacks = std::max(stacks, 2u);
    const std::uint32_t safe_slices = std::max(slices, 3u);

    MeshData mesh;
    mesh.name = "procedural_sphere";
    const std::uint32_t ring_count = safe_stacks + 1u;
    mesh.vertices.reserve(static_cast<std::size_t>(ring_count) * (safe_slices + 1u));
    mesh.indices.reserve(static_cast<std::size_t>(safe_stacks - 1u) * safe_slices * 6u);

    for (std::uint32_t i = 0; i <= safe_stacks; ++i) {
        const float v = static_cast<float>(i) / static_cast<float>(safe_stacks);
        const float phi = math::kPi * v;
        push_latitude_ring(mesh.vertices, safe_radius, 0.0f, phi, v, safe_slices);
    }

    for (std::uint32_t i = 0; i < safe_stacks; ++i) {
        append_ring_indices(mesh.indices, i, ring_count, safe_slices, true, true);
    }

    mesh.bounds = compute_mesh_bounds(mesh.vertices);
    return mesh;
}

MeshData make_capsule(float radius, float half_height, std::uint32_t stacks, std::uint32_t slices) {
    const float safe_radius = std::max(radius, math::kEpsilon);
    const float safe_half_h = std::max(half_height, 0.0f);
    const std::uint32_t hemi_stacks = std::max(stacks, 2u);
    const std::uint32_t safe_slices = std::max(slices, 3u);

    if (safe_half_h <= math::kEpsilon) {
        MeshData sphere = make_sphere(safe_radius, hemi_stacks * 2u, safe_slices);
        sphere.name = "procedural_capsule";
        return sphere;
    }

    MeshData mesh;
    mesh.name = "procedural_capsule";
    const std::uint32_t ring_count = (hemi_stacks + 1u) * 2u;
    mesh.vertices.reserve(static_cast<std::size_t>(ring_count) * (safe_slices + 1u));
    mesh.indices.reserve(static_cast<std::size_t>(ring_count - 2u) * safe_slices * 6u);

    const float total_height = 2.0f * (safe_half_h + safe_radius);
    const float top_y = safe_half_h + safe_radius;
    auto v_for_y = [&](float y) noexcept {
        return math::saturate((top_y - y) / total_height);
    };

    for (std::uint32_t i = 0; i <= hemi_stacks; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(hemi_stacks);
        const float phi = math::kHalfPi * t;
        const float y = safe_half_h + safe_radius * std::cos(phi);
        push_latitude_ring(mesh.vertices, safe_radius, safe_half_h, phi, v_for_y(y), safe_slices);
    }

    for (std::uint32_t i = 0; i <= hemi_stacks; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(hemi_stacks);
        const float phi = math::kHalfPi + math::kHalfPi * t;
        const float y = -safe_half_h + safe_radius * std::cos(phi);
        push_latitude_ring(mesh.vertices, safe_radius, -safe_half_h, phi, v_for_y(y), safe_slices);
    }

    for (std::uint32_t r = 0; r + 1u < ring_count; ++r) {
        append_ring_indices(mesh.indices, r, ring_count, safe_slices, true, true);
    }

    mesh.bounds = compute_mesh_bounds(mesh.vertices);
    return mesh;
}

MeshData make_box(const math::vec3& half_extents) {
    const float hx = std::max(half_extents.x, math::kEpsilon);
    const float hy = std::max(half_extents.y, math::kEpsilon);
    const float hz = std::max(half_extents.z, math::kEpsilon);

    MeshData mesh;
    mesh.name = "procedural_box";
    mesh.vertices.reserve(24);
    mesh.indices.reserve(36);

    const math::vec2 uv0{0.0f, 1.0f};
    const math::vec2 uv1{1.0f, 1.0f};
    const math::vec2 uv2{1.0f, 0.0f};
    const math::vec2 uv3{0.0f, 0.0f};

    push_quad(mesh, {-hx, -hy, hz}, {hx, -hy, hz}, {hx, hy, hz}, {-hx, hy, hz}, {0.0f, 0.0f, 1.0f},
              {1.0f, 0.0f, 0.0f}, uv0, uv1, uv2, uv3);
    push_quad(mesh, {hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx, hy, -hz}, {hx, hy, -hz},
              {0.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, 0.0f}, uv0, uv1, uv2, uv3);
    push_quad(mesh, {hx, -hy, hz}, {hx, -hy, -hz}, {hx, hy, -hz}, {hx, hy, hz}, {1.0f, 0.0f, 0.0f},
              {0.0f, 0.0f, -1.0f}, uv0, uv1, uv2, uv3);
    push_quad(mesh, {-hx, -hy, -hz}, {-hx, -hy, hz}, {-hx, hy, hz}, {-hx, hy, -hz},
              {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, uv0, uv1, uv2, uv3);
    push_quad(mesh, {-hx, hy, hz}, {hx, hy, hz}, {hx, hy, -hz}, {-hx, hy, -hz}, {0.0f, 1.0f, 0.0f},
              {1.0f, 0.0f, 0.0f}, uv0, uv1, uv2, uv3);
    push_quad(mesh, {-hx, -hy, -hz}, {hx, -hy, -hz}, {hx, -hy, hz}, {-hx, -hy, hz},
              {0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, uv0, uv1, uv2, uv3);

    mesh.bounds = compute_mesh_bounds(mesh.vertices);
    return mesh;
}

ModelAsset make_arena_room(const math::vec3& half_extents) {
    const float hx = std::max(half_extents.x, math::kEpsilon);
    const float h = std::max(2.0f * half_extents.y, math::kEpsilon);
    const float hz = std::max(half_extents.z, math::kEpsilon);
    const float w = 2.0f * hx;
    const float d = 2.0f * hz;

    MeshData room;
    room.name = "procedural_arena_room";
    room.material_index = 0;
    room.vertices.reserve(24);
    room.indices.reserve(36);

    // Inward-facing CCW winding so interior faces are front-facing from player spawn.
    push_quad(room, {-hx, 0.0f, hz}, {hx, 0.0f, hz}, {hx, 0.0f, -hz}, {-hx, 0.0f, -hz},
              {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {w, 0.0f}, {w, d}, {0.0f, d});
    push_quad(room, {-hx, h, -hz}, {hx, h, -hz}, {hx, h, hz}, {-hx, h, hz}, {0.0f, -1.0f, 0.0f},
              {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {w, 0.0f}, {w, d}, {0.0f, d});
    push_quad(room, {-hx, 0.0f, -hz}, {hx, 0.0f, -hz}, {hx, h, -hz}, {-hx, h, -hz},
              {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {w, 0.0f}, {w, h}, {0.0f, h});
    push_quad(room, {hx, 0.0f, hz}, {-hx, 0.0f, hz}, {-hx, h, hz}, {hx, h, hz}, {0.0f, 0.0f, -1.0f},
              {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}, {w, 0.0f}, {w, h}, {0.0f, h});
    push_quad(room, {hx, 0.0f, -hz}, {hx, 0.0f, hz}, {hx, h, hz}, {hx, h, -hz}, {-1.0f, 0.0f, 0.0f},
              {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {d, 0.0f}, {d, h}, {0.0f, h});
    push_quad(room, {-hx, 0.0f, hz}, {-hx, 0.0f, -hz}, {-hx, h, -hz}, {-hx, h, hz},
              {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}, {d, 0.0f}, {d, h}, {0.0f, h});

    room.bounds = compute_mesh_bounds(room.vertices);

    MaterialData mat;
    mat.name = "arena_grid";
    mat.base_color_factor = {0.22f, 0.25f, 0.30f, 1.0f};
    mat.metallic_factor = 0.0f;
    mat.roughness_factor = 0.85f;
    mat.procedural_grid = true;

    ModelAsset asset;
    asset.combined_collision = make_collision_mesh(room);
    asset.meshes.push_back(std::move(room));
    asset.materials.push_back(std::move(mat));
    return asset;
}

CollisionMesh make_collision_mesh(const MeshData& mesh) {
    CollisionMesh col;
    col.positions.reserve(mesh.vertices.size());
    col.local_bounds = math::AABB::empty();
    for (const VertexPbr& v : mesh.vertices) {
        col.positions.push_back(v.position);
        col.local_bounds.expand(v.position);
    }
    col.indices = mesh.indices;
    return col;
}

} // namespace aim::assets
