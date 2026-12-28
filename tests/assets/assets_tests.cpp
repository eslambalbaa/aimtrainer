#include "core/i_assets.hpp"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace aim;

struct TempDir {
    std::filesystem::path path;

    explicit TempDir(std::string_view name) : path(std::filesystem::temp_directory_path() / name) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

double signed_volume(const MeshData& mesh) {
    double vol6 = 0.0;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const math::vec3& p0 = mesh.vertices[mesh.indices[i + 0]].position;
        const math::vec3& p1 = mesh.vertices[mesh.indices[i + 1]].position;
        const math::vec3& p2 = mesh.vertices[mesh.indices[i + 2]].position;
        vol6 += static_cast<double>(math::dot(p0, math::cross(p1, p2)));
    }
    return vol6 / 6.0;
}

void check_mesh_invariants(const MeshData& mesh) {
    REQUIRE(!mesh.vertices.empty());
    REQUIRE(!mesh.indices.empty());
    REQUIRE((mesh.indices.size() % 3) == 0);
    CHECK(mesh.bounds.valid());

    for (std::uint32_t idx : mesh.indices) {
        CHECK(idx < mesh.vertices.size());
    }

    for (const VertexPbr& v : mesh.vertices) {
        CHECK(math::approx_equal(math::length(v.normal), 1.0f, 1.0e-4f));
        const math::vec3 t{v.tangent[0], v.tangent[1], v.tangent[2]};
        CHECK(math::approx_equal(math::length(t), 1.0f, 1.0e-4f));
        CHECK(std::fabs(math::dot(v.normal, t)) < 1.0e-3f);
        CHECK((v.tangent[3] == 1.0f || v.tangent[3] == -1.0f));
        CHECK(mesh.bounds.contains(v.position));
    }

    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const VertexPbr& v0 = mesh.vertices[mesh.indices[i + 0]];
        const VertexPbr& v1 = mesh.vertices[mesh.indices[i + 1]];
        const VertexPbr& v2 = mesh.vertices[mesh.indices[i + 2]];
        const math::vec3 geo = math::cross(v1.position - v0.position, v2.position - v0.position);
        const float geo_len = math::length(geo);
        REQUIRE(geo_len > 1.0e-7f);
        const math::vec3 avg_n = math::normalize(v0.normal + v1.normal + v2.normal);
        CHECK(math::dot(geo / geo_len, avg_n) > 0.0f);
    }
}

void append_u32_le(std::vector<std::uint8_t>& out, std::uint32_t val) {
    out.push_back(static_cast<std::uint8_t>(val & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((val >> 8u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((val >> 16u) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((val >> 24u) & 0xFFu));
}

std::vector<std::uint8_t> build_minimal_glb() {
    // Single CCW triangle translated by node (+2, +3, -4) with float positions/UVs and uint16
    // indices.
    const float positions[9]{
        0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
    };
    const float uvs[6]{
        0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f,
    };
    const std::uint16_t indices[3]{0, 1, 2};

    std::vector<std::uint8_t> bin;
    const auto append_bytes = [&](const void* data, std::size_t size) {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        bin.insert(bin.end(), bytes, bytes + size);
    };
    append_bytes(positions, sizeof(positions)); // offset 0, len 36
    append_bytes(uvs, sizeof(uvs));             // offset 36, len 24
    append_bytes(indices, sizeof(indices));     // offset 60, len 6
    while ((bin.size() % 4u) != 0u) {
        bin.push_back(0u);
    }

    const std::string json = R"({
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "translation": [2.0, 3.0, -4.0]}],
        "materials": [{
            "name": "test_mat",
            "pbrMetallicRoughness": {
                "baseColorFactor": [0.2, 0.6, 0.9, 1.0],
                "metallicFactor": 0.25,
                "roughnessFactor": 0.4
            },
            "emissiveFactor": [0.1, 0.2, 0.3]
        }],
        "meshes": [{
            "name": "tri_mesh",
            "primitives": [{
                "attributes": {"POSITION": 0, "TEXCOORD_0": 1},
                "indices": 2,
                "material": 0
            }]
        }],
        "buffers": [{"byteLength": 68}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": 36, "target": 34962},
            {"buffer": 0, "byteOffset": 36, "byteLength": 24, "target": 34962},
            {"buffer": 0, "byteOffset": 60, "byteLength": 6, "target": 34963}
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
            {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"},
            {"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"}
        ]
    })";

    std::vector<std::uint8_t> json_bytes(json.begin(), json.end());
    while ((json_bytes.size() % 4u) != 0u) {
        json_bytes.push_back(static_cast<std::uint8_t>(' '));
    }

    const auto total_len = static_cast<std::uint32_t>(12 + 8 + json_bytes.size() + 8 + bin.size());
    std::vector<std::uint8_t> glb;
    glb.reserve(total_len);
    append_u32_le(glb, 0x46546C67u); // "glTF"
    append_u32_le(glb, 2u);
    append_u32_le(glb, total_len);
    append_u32_le(glb, static_cast<std::uint32_t>(json_bytes.size()));
    append_u32_le(glb, 0x4E4F534Au); // "JSON"
    glb.insert(glb.end(), json_bytes.begin(), json_bytes.end());
    append_u32_le(glb, static_cast<std::uint32_t>(bin.size()));
    append_u32_le(glb, 0x004E4942u); // "BIN\0"
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

void write_file_bytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    REQUIRE(out.is_open());
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
}

} // namespace

TEST_CASE("Procedural sphere is valid outward CCW solid") {
    auto loader = create_asset_loader();
    const float r = 0.75f;
    const MeshData sphere = loader->generate_sphere(r, 24, 32);

    check_mesh_invariants(sphere);
    CHECK(sphere.vertices.size() == 25u * 33u);
    CHECK(math::approx_equal(sphere.bounds.min.y, -r, 1.0e-4f));
    CHECK(math::approx_equal(sphere.bounds.max.y, r, 1.0e-4f));

    const double rd = static_cast<double>(r);
    const double expected_vol = (4.0 / 3.0) * static_cast<double>(math::kPi) * rd * rd * rd;
    const double actual_vol = signed_volume(sphere);
    CHECK(actual_vol > 0.0);
    CHECK(std::fabs(actual_vol - expected_vol) < expected_vol * 0.02);
}

TEST_CASE("Procedural capsule matches endpoints and volume") {
    auto loader = create_asset_loader();
    const float r = 0.3f;
    const float half_h = 0.6f;
    const MeshData capsule = loader->generate_capsule(r, half_h, 12, 32);

    check_mesh_invariants(capsule);
    CHECK(math::approx_equal(capsule.bounds.min.y, -(half_h + r), 1.0e-4f));
    CHECK(math::approx_equal(capsule.bounds.max.y, half_h + r, 1.0e-4f));
    CHECK(math::approx_equal(capsule.bounds.max.x, r, 1.0e-4f));

    const double rd = static_cast<double>(r);
    const double hd = static_cast<double>(half_h);
    const double expected_vol =
        static_cast<double>(math::kPi) * rd * rd * (2.0 * hd + (4.0 / 3.0) * rd);
    const double actual_vol = signed_volume(capsule);
    CHECK(actual_vol > 0.0);
    CHECK(std::fabs(actual_vol - expected_vol) < expected_vol * 0.02);

    const MeshData zero_h = loader->generate_capsule(r, 0.0f, 8, 24);
    check_mesh_invariants(zero_h);
    CHECK(math::approx_equal(zero_h.bounds.max.y, r, 1.0e-4f));
}

TEST_CASE("Procedural box has 24 sharp vertices and exact volume") {
    auto loader = create_asset_loader();
    const math::vec3 he{1.5f, 2.0f, 0.5f};
    const MeshData box = loader->generate_box(he);

    CHECK(box.vertices.size() == 24u);
    CHECK(box.indices.size() == 36u);
    check_mesh_invariants(box);
    CHECK(math::approx_equal(box.bounds.min.x, -he.x, 1.0e-5f));
    CHECK(math::approx_equal(box.bounds.max.x, he.x, 1.0e-5f));
    CHECK(math::approx_equal(box.bounds.min.y, -he.y, 1.0e-5f));
    CHECK(math::approx_equal(box.bounds.max.y, he.y, 1.0e-5f));
    CHECK(math::approx_equal(box.bounds.min.z, -he.z, 1.0e-5f));
    CHECK(math::approx_equal(box.bounds.max.z, he.z, 1.0e-5f));

    const double expected_vol =
        8.0 * static_cast<double>(he.x) * static_cast<double>(he.y) * static_cast<double>(he.z);
    CHECK(std::fabs(signed_volume(box) - expected_vol) < 1.0e-4);
}

TEST_CASE("Procedural arena room faces inward with world-meter UVs") {
    auto loader = create_asset_loader();
    const math::vec3 he{10.0f, 4.0f, 12.0f};
    const ModelAsset room = loader->generate_arena_room(he);

    REQUIRE(room.meshes.size() == 1u);
    REQUIRE(room.materials.size() == 1u);
    CHECK(room.materials[0].procedural_grid);

    const MeshData& mesh = room.meshes[0];
    CHECK(mesh.vertices.size() == 24u);
    CHECK(mesh.indices.size() == 36u);
    check_mesh_invariants(mesh);
    CHECK(math::approx_equal(mesh.bounds.min.y, 0.0f, 1.0e-5f));
    CHECK(math::approx_equal(mesh.bounds.max.y, 2.0f * he.y, 1.0e-5f));

    const math::vec3 interior_center{0.0f, he.y, 0.0f};
    for (const VertexPbr& v : mesh.vertices) {
        CHECK(math::dot(v.normal, interior_center - v.position) > 0.0f);
    }

    CHECK(room.combined_collision.positions.size() == mesh.vertices.size());
    CHECK(room.combined_collision.indices.size() == mesh.indices.size());
    CHECK(room.combined_collision.local_bounds.valid());
}

TEST_CASE("build_collision_mesh copies positions, indices, and bounds") {
    auto loader = create_asset_loader();
    const MeshData box = loader->generate_box({1.0f, 2.0f, 3.0f});
    const CollisionMesh col = loader->build_collision_mesh(box);

    CHECK(col.positions.size() == box.vertices.size());
    CHECK(col.indices == box.indices);
    CHECK(math::approx_equal(col.local_bounds.min.x, -1.0f, 1.0e-5f));
    CHECK(math::approx_equal(col.local_bounds.max.z, 3.0f, 1.0e-5f));
}

TEST_CASE("load_glb parses minimal binary glTF and applies node transforms") {
    TempDir tmp("aimtrainer_assets_tests_glb");
    const std::filesystem::path glb_path = tmp.path / "triangle.glb";
    write_file_bytes(glb_path, build_minimal_glb());

    auto loader = create_asset_loader();
    const Result<ModelAsset> result = loader->load_glb(glb_path);
    REQUIRE(result.ok());

    const ModelAsset& asset = result.value();
    REQUIRE(asset.meshes.size() == 1u);
    REQUIRE(asset.materials.size() == 1u);

    const MeshData& mesh = asset.meshes[0];
    REQUIRE(mesh.vertices.size() == 3u);
    REQUIRE(mesh.indices.size() == 3u);
    check_mesh_invariants(mesh);

    CHECK(math::approx_equal(mesh.vertices[0].position.x, 2.0f, 1.0e-5f));
    CHECK(math::approx_equal(mesh.vertices[0].position.y, 3.0f, 1.0e-5f));
    CHECK(math::approx_equal(mesh.vertices[0].position.z, -4.0f, 1.0e-5f));
    CHECK(math::approx_equal(mesh.vertices[1].position.x, 3.0f, 1.0e-5f));
    CHECK(math::approx_equal(mesh.vertices[2].position.y, 4.0f, 1.0e-5f));
    CHECK(math::approx_equal(mesh.vertices[0].normal.z, 1.0f, 1.0e-5f));
    CHECK(math::approx_equal(mesh.vertices[1].uv.x, 1.0f, 1.0e-5f));

    CHECK(asset.materials[0].name == "test_mat");
    CHECK(math::approx_equal(asset.materials[0].base_color_factor.y, 0.6f, 1.0e-5f));
    CHECK(math::approx_equal(asset.materials[0].metallic_factor, 0.25f, 1.0e-5f));
    CHECK(math::approx_equal(asset.materials[0].roughness_factor, 0.4f, 1.0e-5f));
    CHECK(math::approx_equal(asset.materials[0].emissive_factor.z, 0.3f, 1.0e-5f));

    CHECK(asset.combined_collision.positions.size() == 3u);
    CHECK(asset.combined_collision.indices.size() == 3u);
    CHECK(asset.combined_collision.local_bounds.valid());
}

TEST_CASE("load_glb returns descriptive errors on missing or invalid files") {
    TempDir tmp("aimtrainer_assets_tests_err");
    auto loader = create_asset_loader();

    const Result<ModelAsset> missing = loader->load_glb(tmp.path / "does_not_exist.glb");
    REQUIRE(!missing.ok());
    CHECK(missing.error().code == ErrorCode::NotFound);

    const std::filesystem::path bad_glb = tmp.path / "corrupt.glb";
    write_file_bytes(bad_glb, {'B', 'A', 'D', '!'});
    const Result<ModelAsset> corrupt = loader->load_glb(bad_glb);
    REQUIRE(!corrupt.ok());
    CHECK(corrupt.error().code == ErrorCode::AssetError);

    const std::filesystem::path bad_ext = tmp.path / "model.obj";
    write_file_bytes(bad_ext, {'v', ' ', '0'});
    const Result<ModelAsset> wrong_ext = loader->load_glb(bad_ext);
    REQUIRE(!wrong_ext.ok());
    CHECK(wrong_ext.error().code == ErrorCode::AssetError);
}
