#include "core/i_assets.hpp"

#include "gltf_loader.hpp"
#include "primitives.hpp"

#include <memory>

namespace aim {

namespace {

class AssetLoader final : public IAssetLoader {
public:
    Result<ModelAsset> load_glb(const std::filesystem::path& path) const override {
        return assets::load_gltf_model(path);
    }

    [[nodiscard]] MeshData generate_sphere(float radius, std::uint32_t stacks,
                                           std::uint32_t slices) const override {
        return assets::make_sphere(radius, stacks, slices);
    }

    [[nodiscard]] MeshData generate_capsule(float radius, float half_height, std::uint32_t stacks,
                                            std::uint32_t slices) const override {
        return assets::make_capsule(radius, half_height, stacks, slices);
    }

    [[nodiscard]] MeshData generate_box(const math::vec3& half_extents) const override {
        return assets::make_box(half_extents);
    }

    [[nodiscard]] ModelAsset generate_arena_room(const math::vec3& half_extents) const override {
        return assets::make_arena_room(half_extents);
    }

    [[nodiscard]] CollisionMesh build_collision_mesh(const MeshData& mesh) const override {
        return assets::make_collision_mesh(mesh);
    }
};

} // namespace

std::unique_ptr<IAssetLoader> create_asset_loader() {
    return std::make_unique<AssetLoader>();
}

} // namespace aim
