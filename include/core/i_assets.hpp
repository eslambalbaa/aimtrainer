#pragma once

#include "core/result.hpp"
#include "core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace aim {

// Tightly packed 48-byte PBR vertex layout matching VkVertexInputAttributeDescription
// offsets (0, 12, 24, 40) with zero implicit padding.
struct VertexPbr {
    math::vec3 position{};
    math::vec3 normal{0.0f, 1.0f, 0.0f};
    float tangent[4]{1.0f, 0.0f, 0.0f, 1.0f};
    math::vec2 uv{};
};

static_assert(sizeof(VertexPbr) == 48, "VertexPbr must be tightly packed to 48 bytes");
static_assert(offsetof(VertexPbr, position) == 0);
static_assert(offsetof(VertexPbr, normal) == 12);
static_assert(offsetof(VertexPbr, tangent) == 24);
static_assert(offsetof(VertexPbr, uv) == 40);
static_assert(std::is_trivially_copyable_v<VertexPbr> && std::is_standard_layout_v<VertexPbr>);

struct TextureData {
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t channels = 4;
    bool srgb = true;
    std::vector<std::uint8_t> pixels;
};

struct MaterialData {
    std::string name;
    math::vec4 base_color_factor{1.0f, 1.0f, 1.0f, 1.0f};
    math::vec3 emissive_factor{0.0f, 0.0f, 0.0f};
    float metallic_factor = 0.0f;
    float roughness_factor = 0.55f;
    std::int32_t albedo_texture_index = -1;
    std::int32_t normal_texture_index = -1;
    std::int32_t metallic_roughness_texture_index = -1;
    bool procedural_grid = false;
    bool double_sided = false;
};

struct MeshData {
    std::string name;
    std::vector<VertexPbr> vertices;
    std::vector<std::uint32_t> indices;
    math::AABB bounds = math::AABB::empty();
    std::uint32_t material_index = 0;
};

struct ModelAsset {
    std::vector<MeshData> meshes;
    std::vector<MaterialData> materials;
    std::vector<TextureData> textures;
    CollisionMesh combined_collision;
};

class IAssetLoader : public NonCopyable {
public:
    virtual ~IAssetLoader() = default;

    // Loads a binary glTF (.glb) or glTF (.gltf) asset with CCW right-handed (+Y up) geometry.
    virtual Result<ModelAsset> load_glb(const std::filesystem::path& path) const = 0;

    // Procedural CCW primitives for fallback arenas and analytical target visuals.
    [[nodiscard]] virtual MeshData generate_sphere(float radius, std::uint32_t stacks = 24,
                                                   std::uint32_t slices = 32) const = 0;
    [[nodiscard]] virtual MeshData generate_capsule(float radius, float half_height,
                                                    std::uint32_t stacks = 12,
                                                    std::uint32_t slices = 32) const = 0;
    [[nodiscard]] virtual MeshData generate_box(const math::vec3& half_extents) const = 0;
    [[nodiscard]] virtual ModelAsset generate_arena_room(const math::vec3& half_extents) const = 0;

    [[nodiscard]] virtual CollisionMesh build_collision_mesh(const MeshData& mesh) const = 0;
};

std::unique_ptr<IAssetLoader> create_asset_loader();

} // namespace aim
