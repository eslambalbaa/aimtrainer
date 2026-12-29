#include "gltf_loader.hpp"

#include "primitives.hpp"

#include <tiny_gltf.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aim::assets {

namespace {

std::string lowercase_extension(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext;
}

math::mat4 node_local_transform(const tinygltf::Node& node) noexcept {
    if (node.matrix.size() == 16) {
        math::mat4 m;
        for (std::size_t col = 0; col < 4; ++col) {
            m.col[col] = {
                static_cast<float>(node.matrix[col * 4 + 0]),
                static_cast<float>(node.matrix[col * 4 + 1]),
                static_cast<float>(node.matrix[col * 4 + 2]),
                static_cast<float>(node.matrix[col * 4 + 3]),
            };
        }
        return m;
    }

    math::vec3 t{0.0f, 0.0f, 0.0f};
    if (node.translation.size() == 3) {
        t = {
            static_cast<float>(node.translation[0]),
            static_cast<float>(node.translation[1]),
            static_cast<float>(node.translation[2]),
        };
    }

    math::quat r = math::quat::identity();
    if (node.rotation.size() == 4) {
        r = math::normalize(math::quat{
            static_cast<float>(node.rotation[0]),
            static_cast<float>(node.rotation[1]),
            static_cast<float>(node.rotation[2]),
            static_cast<float>(node.rotation[3]),
        });
    }

    math::vec3 s{1.0f, 1.0f, 1.0f};
    if (node.scale.size() == 3) {
        s = {
            static_cast<float>(node.scale[0]),
            static_cast<float>(node.scale[1]),
            static_cast<float>(node.scale[2]),
        };
    }

    return math::mat4::trs(t, r, s);
}

bool accessor_span_fits(std::size_t bv_offset, std::size_t acc_offset, std::size_t count,
                        std::size_t stride, std::size_t elem_size, std::size_t buf_size) noexcept {
    if (count == 0) {
        return true;
    }
    if (bv_offset > buf_size || acc_offset > buf_size - bv_offset) {
        return false;
    }
    const std::size_t remaining = buf_size - bv_offset - acc_offset;
    if (elem_size > remaining) {
        return false;
    }
    if (stride == 0) {
        return count == 1;
    }
    return (count - 1) <= (remaining - elem_size) / stride;
}

const std::uint8_t* accessor_element_ptr(const tinygltf::Model& model,
                                         const tinygltf::Accessor& accessor, std::size_t index,
                                         std::size_t stride) noexcept {
    const tinygltf::BufferView& bv =
        model.bufferViews[static_cast<std::size_t>(accessor.bufferView)];
    const tinygltf::Buffer& buf = model.buffers[static_cast<std::size_t>(bv.buffer)];
    const std::size_t offset = bv.byteOffset + accessor.byteOffset + index * stride;
    return buf.data.data() + offset;
}

bool read_vec3_float(const tinygltf::Model& model, const tinygltf::Accessor& accessor,
                     std::vector<math::vec3>& out) {
    if (accessor.type != TINYGLTF_TYPE_VEC3 ||
        accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT || accessor.bufferView < 0) {
        return false;
    }
    const auto bv_idx = static_cast<std::size_t>(accessor.bufferView);
    if (bv_idx >= model.bufferViews.size()) {
        return false;
    }
    const tinygltf::BufferView& bv = model.bufferViews[bv_idx];
    const auto buf_idx = static_cast<std::size_t>(bv.buffer);
    if (buf_idx >= model.buffers.size()) {
        return false;
    }
    const int stride_i = accessor.ByteStride(bv);
    if (stride_i <= 0) {
        return false;
    }
    const auto stride = static_cast<std::size_t>(stride_i);
    const std::size_t buf_size = model.buffers[buf_idx].data.size();
    if (!accessor_span_fits(bv.byteOffset, accessor.byteOffset, accessor.count, stride,
                            sizeof(float) * 3, buf_size)) {
        return false;
    }

    out.resize(accessor.count);
    for (std::size_t i = 0; i < accessor.count; ++i) {
        float xyz[3]{};
        std::memcpy(xyz, accessor_element_ptr(model, accessor, i, stride), sizeof(xyz));
        out[i] = {xyz[0], xyz[1], xyz[2]};
    }
    return true;
}

bool read_vec4_float(const tinygltf::Model& model, const tinygltf::Accessor& accessor,
                     std::vector<math::vec4>& out) {
    if (accessor.type != TINYGLTF_TYPE_VEC4 ||
        accessor.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT || accessor.bufferView < 0) {
        return false;
    }
    const auto bv_idx = static_cast<std::size_t>(accessor.bufferView);
    if (bv_idx >= model.bufferViews.size()) {
        return false;
    }
    const tinygltf::BufferView& bv = model.bufferViews[bv_idx];
    const auto buf_idx = static_cast<std::size_t>(bv.buffer);
    if (buf_idx >= model.buffers.size()) {
        return false;
    }
    const int stride_i = accessor.ByteStride(bv);
    if (stride_i <= 0) {
        return false;
    }
    const auto stride = static_cast<std::size_t>(stride_i);
    const std::size_t buf_size = model.buffers[buf_idx].data.size();
    if (!accessor_span_fits(bv.byteOffset, accessor.byteOffset, accessor.count, stride,
                            sizeof(float) * 4, buf_size)) {
        return false;
    }

    out.resize(accessor.count);
    for (std::size_t i = 0; i < accessor.count; ++i) {
        float xyzw[4]{};
        std::memcpy(xyzw, accessor_element_ptr(model, accessor, i, stride), sizeof(xyzw));
        out[i] = {xyzw[0], xyzw[1], xyzw[2], xyzw[3]};
    }
    return true;
}

bool read_vec2_uv(const tinygltf::Model& model, const tinygltf::Accessor& accessor,
                  std::vector<math::vec2>& out) {
    if (accessor.type != TINYGLTF_TYPE_VEC2 || accessor.bufferView < 0) {
        return false;
    }
    const auto bv_idx = static_cast<std::size_t>(accessor.bufferView);
    if (bv_idx >= model.bufferViews.size()) {
        return false;
    }
    const tinygltf::BufferView& bv = model.bufferViews[bv_idx];
    const auto buf_idx = static_cast<std::size_t>(bv.buffer);
    if (buf_idx >= model.buffers.size()) {
        return false;
    }
    const int stride_i = accessor.ByteStride(bv);
    if (stride_i <= 0) {
        return false;
    }
    const auto stride = static_cast<std::size_t>(stride_i);
    const std::size_t buf_size = model.buffers[buf_idx].data.size();

    out.resize(accessor.count);
    if (accessor.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
        if (!accessor_span_fits(bv.byteOffset, accessor.byteOffset, accessor.count, stride,
                                sizeof(float) * 2, buf_size)) {
            return false;
        }
        for (std::size_t i = 0; i < accessor.count; ++i) {
            float uv[2]{};
            std::memcpy(uv, accessor_element_ptr(model, accessor, i, stride), sizeof(uv));
            out[i] = {uv[0], uv[1]};
        }
        return true;
    }
    if (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
        if (!accessor_span_fits(bv.byteOffset, accessor.byteOffset, accessor.count, stride, 2,
                                buf_size)) {
            return false;
        }
        for (std::size_t i = 0; i < accessor.count; ++i) {
            const std::uint8_t* ptr = accessor_element_ptr(model, accessor, i, stride);
            out[i] = {static_cast<float>(ptr[0]) / 255.0f, static_cast<float>(ptr[1]) / 255.0f};
        }
        return true;
    }
    if (accessor.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
        if (!accessor_span_fits(bv.byteOffset, accessor.byteOffset, accessor.count, stride,
                                sizeof(std::uint16_t) * 2, buf_size)) {
            return false;
        }
        for (std::size_t i = 0; i < accessor.count; ++i) {
            std::uint16_t uv[2]{};
            std::memcpy(uv, accessor_element_ptr(model, accessor, i, stride), sizeof(uv));
            out[i] = {static_cast<float>(uv[0]) / 65535.0f, static_cast<float>(uv[1]) / 65535.0f};
        }
        return true;
    }
    return false;
}

bool read_indices(const tinygltf::Model& model, const tinygltf::Accessor& accessor,
                  std::vector<std::uint32_t>& out) {
    if (accessor.type != TINYGLTF_TYPE_SCALAR || accessor.bufferView < 0) {
        return false;
    }
    const auto bv_idx = static_cast<std::size_t>(accessor.bufferView);
    if (bv_idx >= model.bufferViews.size()) {
        return false;
    }
    const tinygltf::BufferView& bv = model.bufferViews[bv_idx];
    const auto buf_idx = static_cast<std::size_t>(bv.buffer);
    if (buf_idx >= model.buffers.size()) {
        return false;
    }
    const int stride_i = accessor.ByteStride(bv);
    if (stride_i <= 0) {
        return false;
    }
    const auto stride = static_cast<std::size_t>(stride_i);
    const std::size_t buf_size = model.buffers[buf_idx].data.size();

    std::size_t elem_size = 0;
    switch (accessor.componentType) {
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
        elem_size = sizeof(std::uint8_t);
        break;
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
        elem_size = sizeof(std::uint16_t);
        break;
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT:
        elem_size = sizeof(std::uint32_t);
        break;
    default:
        return false;
    }
    if (!accessor_span_fits(bv.byteOffset, accessor.byteOffset, accessor.count, stride, elem_size,
                            buf_size)) {
        return false;
    }

    out.resize(accessor.count);
    for (std::size_t i = 0; i < accessor.count; ++i) {
        const std::size_t elem_offset = bv.byteOffset + accessor.byteOffset + i * stride;
        switch (accessor.componentType) {
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
            out[i] = static_cast<std::uint32_t>(model.buffers[buf_idx].data[elem_offset]);
            break;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
            std::uint16_t v = 0;
            std::memcpy(&v, model.buffers[buf_idx].data.data() + elem_offset, sizeof(v));
            out[i] = static_cast<std::uint32_t>(v);
            break;
        }
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
            std::uint32_t v = 0;
            std::memcpy(&v, model.buffers[buf_idx].data.data() + elem_offset, sizeof(v));
            out[i] = v;
            break;
        }
        default:
            return false;
        }
    }
    return true;
}

void generate_normals(MeshData& mesh) noexcept {
    for (VertexPbr& v : mesh.vertices) {
        v.normal = {0.0f, 0.0f, 0.0f};
    }

    const std::size_t tri_count = mesh.indices.size() / 3;
    for (std::size_t i = 0; i < tri_count; ++i) {
        const std::uint32_t i0 = mesh.indices[i * 3 + 0];
        const std::uint32_t i1 = mesh.indices[i * 3 + 1];
        const std::uint32_t i2 = mesh.indices[i * 3 + 2];
        const math::vec3 e1 = mesh.vertices[i1].position - mesh.vertices[i0].position;
        const math::vec3 e2 = mesh.vertices[i2].position - mesh.vertices[i0].position;
        // Area-weighted cross product produces smooth normals on shared vertices and exact
        // flat face normals when vertices are unshared.
        const math::vec3 weighted_n = math::cross(e1, e2);
        mesh.vertices[i0].normal += weighted_n;
        mesh.vertices[i1].normal += weighted_n;
        mesh.vertices[i2].normal += weighted_n;
    }

    for (VertexPbr& v : mesh.vertices) {
        v.normal = math::safe_normalize(v.normal, {0.0f, 1.0f, 0.0f});
    }
}

void generate_tangents(MeshData& mesh) noexcept {
    std::vector<math::vec3> tan_accum(mesh.vertices.size(), math::vec3{0.0f, 0.0f, 0.0f});
    std::vector<math::vec3> bitan_accum(mesh.vertices.size(), math::vec3{0.0f, 0.0f, 0.0f});

    const std::size_t tri_count = mesh.indices.size() / 3;
    for (std::size_t i = 0; i < tri_count; ++i) {
        const std::uint32_t i0 = mesh.indices[i * 3 + 0];
        const std::uint32_t i1 = mesh.indices[i * 3 + 1];
        const std::uint32_t i2 = mesh.indices[i * 3 + 2];

        const math::vec3 e1 = mesh.vertices[i1].position - mesh.vertices[i0].position;
        const math::vec3 e2 = mesh.vertices[i2].position - mesh.vertices[i0].position;
        const math::vec2 duv1 = mesh.vertices[i1].uv - mesh.vertices[i0].uv;
        const math::vec2 duv2 = mesh.vertices[i2].uv - mesh.vertices[i0].uv;
        const float det = duv1.x * duv2.y - duv2.x * duv1.y;
        if (std::fabs(det) <= math::kEpsilon) {
            continue;
        }
        const float inv_det = 1.0f / det;
        const math::vec3 t = (e1 * duv2.y - e2 * duv1.y) * inv_det;
        const math::vec3 b = (e2 * duv1.x - e1 * duv2.x) * inv_det;

        tan_accum[i0] += t;
        tan_accum[i1] += t;
        tan_accum[i2] += t;
        bitan_accum[i0] += b;
        bitan_accum[i1] += b;
        bitan_accum[i2] += b;
    }

    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        VertexPbr& v = mesh.vertices[i];
        const math::vec3 n = math::safe_normalize(v.normal, {0.0f, 1.0f, 0.0f});
        const math::vec3 ortho = tan_accum[i] - n * math::dot(n, tan_accum[i]);
        const float len = math::length(ortho);
        if (len > math::kEpsilon) {
            const math::vec3 unit_t = ortho / len;
            const float handedness =
                math::dot(math::cross(n, unit_t), bitan_accum[i]) < 0.0f ? -1.0f : 1.0f;
            v.tangent[0] = unit_t.x;
            v.tangent[1] = unit_t.y;
            v.tangent[2] = unit_t.z;
            v.tangent[3] = handedness;
        } else {
            compute_fallback_tangent(n, v.tangent);
        }
    }
}

TextureData decode_image_rgba8(const tinygltf::Image& image, bool srgb) {
    TextureData tex;
    tex.name = image.name;
    tex.width = static_cast<std::uint32_t>(std::max(image.width, 0));
    tex.height = static_cast<std::uint32_t>(std::max(image.height, 0));
    tex.channels = 4;
    tex.srgb = srgb;

    constexpr std::uint32_t kMaxImageDim = 16384u;
    if (tex.width == 0u || tex.height == 0u || tex.width > kMaxImageDim ||
        tex.height > kMaxImageDim || image.component <= 0 || image.image.empty()) {
        return tex;
    }
    const std::size_t pixel_count =
        static_cast<std::size_t>(tex.width) * static_cast<std::size_t>(tex.height);

    const auto src_components = static_cast<std::size_t>(image.component);
    const std::size_t bytes_per_component = image.bits == 16 ? 2u : 1u;
    const auto read_channel = [&](std::size_t pixel_idx, std::size_t ch) -> std::uint8_t {
        const std::size_t base = (pixel_idx * src_components + ch) * bytes_per_component;
        if (base + bytes_per_component > image.image.size()) {
            return ch == 3 ? 255u : 0u;
        }
        if (bytes_per_component == 2u) {
            std::uint16_t val = 0;
            std::memcpy(&val, image.image.data() + base, sizeof(val));
            return static_cast<std::uint8_t>(val >> 8u);
        }
        return image.image[base];
    };

    tex.pixels.resize(pixel_count * 4u);
    for (std::size_t i = 0; i < pixel_count; ++i) {
        const std::uint8_t r = read_channel(i, 0);
        const std::uint8_t g = src_components >= 3 ? read_channel(i, 1) : r;
        const std::uint8_t b = src_components >= 3 ? read_channel(i, 2) : r;
        const std::uint8_t a = src_components == 2
                                   ? read_channel(i, 1)
                                   : (src_components >= 4 ? read_channel(i, 3) : 255u);
        tex.pixels[i * 4u + 0u] = r;
        tex.pixels[i * 4u + 1u] = g;
        tex.pixels[i * 4u + 2u] = b;
        tex.pixels[i * 4u + 3u] = a;
    }
    return tex;
}

class TextureImporter {
public:
    explicit TextureImporter(const tinygltf::Model& gltf) : gltf_(gltf) {}

    std::int32_t import(int gltf_tex_index, bool srgb, std::vector<TextureData>& out_textures) {
        if (gltf_tex_index < 0 ||
            static_cast<std::size_t>(gltf_tex_index) >= gltf_.textures.size()) {
            return -1;
        }
        const std::uint64_t key =
            (static_cast<std::uint64_t>(static_cast<std::uint32_t>(gltf_tex_index)) << 1u) |
            (srgb ? 1u : 0u);
        if (const auto it = remap_.find(key); it != remap_.end()) {
            return it->second;
        }

        const tinygltf::Texture& tex = gltf_.textures[static_cast<std::size_t>(gltf_tex_index)];
        if (tex.source < 0 || static_cast<std::size_t>(tex.source) >= gltf_.images.size()) {
            return -1;
        }
        TextureData decoded =
            decode_image_rgba8(gltf_.images[static_cast<std::size_t>(tex.source)], srgb);
        if (decoded.pixels.empty() || decoded.width == 0 || decoded.height == 0) {
            return -1;
        }
        if (decoded.name.empty()) {
            decoded.name = tex.name;
        }

        const auto out_idx = static_cast<std::int32_t>(out_textures.size());
        out_textures.push_back(std::move(decoded));
        remap_[key] = out_idx;
        return out_idx;
    }

private:
    const tinygltf::Model& gltf_;
    std::unordered_map<std::uint64_t, std::int32_t> remap_;
};

Status extract_primitive(const tinygltf::Model& gltf, const tinygltf::Mesh& gltf_mesh,
                         const tinygltf::Primitive& prim, const math::mat4& world,
                         std::uint32_t material_index, MeshData& out_mesh) {
    if (prim.mode != -1 && prim.mode != TINYGLTF_MODE_TRIANGLES) {
        return Status::error(ErrorCode::Unsupported,
                             "Only TRIANGLES primitive mode is supported in glTF mesh: " +
                                 gltf_mesh.name);
    }

    const auto pos_it = prim.attributes.find("POSITION");
    if (pos_it == prim.attributes.end() || pos_it->second < 0 ||
        static_cast<std::size_t>(pos_it->second) >= gltf.accessors.size()) {
        return Status::error(ErrorCode::AssetError,
                             "glTF primitive missing valid POSITION accessor");
    }

    std::vector<math::vec3> positions;
    if (!read_vec3_float(gltf, gltf.accessors[static_cast<std::size_t>(pos_it->second)],
                         positions)) {
        return Status::error(ErrorCode::AssetError, "Failed to read POSITION accessor");
    }

    std::vector<math::vec3> normals;
    bool has_normals = false;
    if (const auto norm_it = prim.attributes.find("NORMAL");
        norm_it != prim.attributes.end() && norm_it->second >= 0 &&
        static_cast<std::size_t>(norm_it->second) < gltf.accessors.size()) {
        has_normals =
            read_vec3_float(gltf, gltf.accessors[static_cast<std::size_t>(norm_it->second)],
                            normals) &&
            normals.size() == positions.size();
    }

    std::vector<math::vec2> uvs;
    bool has_uvs = false;
    if (const auto uv_it = prim.attributes.find("TEXCOORD_0");
        uv_it != prim.attributes.end() && uv_it->second >= 0 &&
        static_cast<std::size_t>(uv_it->second) < gltf.accessors.size()) {
        has_uvs =
            read_vec2_uv(gltf, gltf.accessors[static_cast<std::size_t>(uv_it->second)], uvs) &&
            uvs.size() == positions.size();
    }

    std::vector<math::vec4> tangents;
    bool has_tangents = false;
    if (const auto tan_it = prim.attributes.find("TANGENT");
        tan_it != prim.attributes.end() && tan_it->second >= 0 &&
        static_cast<std::size_t>(tan_it->second) < gltf.accessors.size()) {
        has_tangents =
            read_vec4_float(gltf, gltf.accessors[static_cast<std::size_t>(tan_it->second)],
                            tangents) &&
            tangents.size() == positions.size();
    }

    std::vector<std::uint32_t> indices;
    if (prim.indices >= 0) {
        if (static_cast<std::size_t>(prim.indices) >= gltf.accessors.size() ||
            !read_indices(gltf, gltf.accessors[static_cast<std::size_t>(prim.indices)], indices)) {
            return Status::error(ErrorCode::AssetError, "Failed to read primitive indices");
        }
    } else {
        indices.resize(positions.size());
        for (std::size_t i = 0; i < positions.size(); ++i) {
            indices[i] = static_cast<std::uint32_t>(i);
        }
    }

    if (indices.size() < 3 || (indices.size() % 3) != 0) {
        return Status::error(ErrorCode::AssetError,
                             "glTF triangle index count must be a non-zero multiple of 3");
    }
    for (std::uint32_t idx : indices) {
        if (idx >= positions.size()) {
            return Status::error(ErrorCode::AssetError, "glTF index out of bounds");
        }
    }

    const math::mat3x4_std140 normal_mat = math::normal_matrix_std140(world);
    const bool mirrored = math::determinant(world) < 0.0f;
    if (mirrored) {
        for (std::size_t i = 0; i < indices.size(); i += 3) {
            std::swap(indices[i + 1], indices[i + 2]);
        }
    }

    out_mesh.name = gltf_mesh.name;
    out_mesh.material_index = material_index;
    out_mesh.indices = std::move(indices);
    out_mesh.vertices.resize(positions.size());

    for (std::size_t i = 0; i < positions.size(); ++i) {
        VertexPbr& v = out_mesh.vertices[i];
        v.position = math::transform_point(world, positions[i]);
        v.uv = has_uvs ? uvs[i] : math::vec2{0.0f, 0.0f};
        if (has_normals) {
            const math::vec3 n = normal_mat.col[0].xyz() * normals[i].x +
                                 normal_mat.col[1].xyz() * normals[i].y +
                                 normal_mat.col[2].xyz() * normals[i].z;
            v.normal = math::safe_normalize(n, {0.0f, 1.0f, 0.0f});
        }
        if (has_tangents && has_normals) {
            const math::vec3 wt = math::transform_direction(world, tangents[i].xyz());
            const math::vec3 ortho = wt - v.normal * math::dot(v.normal, wt);
            const float len = math::length(ortho);
            if (len > math::kEpsilon) {
                const math::vec3 unit_t = ortho / len;
                v.tangent[0] = unit_t.x;
                v.tangent[1] = unit_t.y;
                v.tangent[2] = unit_t.z;
                v.tangent[3] = mirrored ? -tangents[i].w : tangents[i].w;
            } else {
                compute_fallback_tangent(v.normal, v.tangent);
            }
        }
    }

    if (!has_normals) {
        generate_normals(out_mesh);
    }
    if (!has_tangents || !has_normals) {
        generate_tangents(out_mesh);
    }

    out_mesh.bounds = compute_mesh_bounds(out_mesh.vertices);
    return Status::ok_status();
}

Status traverse_node(const tinygltf::Model& gltf, int node_idx, const math::mat4& parent_world,
                     std::vector<bool>& active_stack, ModelAsset& out_asset) {
    if (node_idx < 0 || static_cast<std::size_t>(node_idx) >= gltf.nodes.size()) {
        return Status::ok_status();
    }
    const auto idx = static_cast<std::size_t>(node_idx);
    if (active_stack[idx]) {
        return Status::error(ErrorCode::AssetError, "Cyclic node hierarchy detected in glTF asset");
    }
    active_stack[idx] = true;

    const tinygltf::Node& node = gltf.nodes[idx];
    const math::mat4 world = parent_world * node_local_transform(node);

    if (node.mesh >= 0 && static_cast<std::size_t>(node.mesh) < gltf.meshes.size()) {
        const tinygltf::Mesh& gltf_mesh = gltf.meshes[static_cast<std::size_t>(node.mesh)];
        for (const tinygltf::Primitive& prim : gltf_mesh.primitives) {
            const std::uint32_t mat_idx =
                (prim.material >= 0 &&
                 static_cast<std::size_t>(prim.material) < out_asset.materials.size())
                    ? static_cast<std::uint32_t>(prim.material)
                    : 0u;
            MeshData mesh;
            const Status st = extract_primitive(gltf, gltf_mesh, prim, world, mat_idx, mesh);
            if (!st.ok()) {
                active_stack[idx] = false;
                return st;
            }
            out_asset.meshes.push_back(std::move(mesh));
        }
    }

    for (int child : node.children) {
        const Status st = traverse_node(gltf, child, world, active_stack, out_asset);
        if (!st.ok()) {
            active_stack[idx] = false;
            return st;
        }
    }
    active_stack[idx] = false;
    return Status::ok_status();
}

CollisionMesh combine_collision_meshes(const std::vector<MeshData>& meshes) {
    CollisionMesh combined;
    combined.local_bounds = math::AABB::empty();

    std::size_t total_verts = 0;
    std::size_t total_indices = 0;
    for (const MeshData& mesh : meshes) {
        total_verts += mesh.vertices.size();
        total_indices += mesh.indices.size();
    }
    combined.positions.reserve(total_verts);
    combined.indices.reserve(total_indices);

    for (const MeshData& mesh : meshes) {
        const auto vertex_offset = static_cast<std::uint32_t>(combined.positions.size());
        for (const VertexPbr& v : mesh.vertices) {
            combined.positions.push_back(v.position);
            combined.local_bounds.expand(v.position);
        }
        for (std::uint32_t idx : mesh.indices) {
            combined.indices.push_back(vertex_offset + idx);
        }
    }
    return combined;
}

} // namespace

Result<ModelAsset> load_gltf_model(const std::filesystem::path& path) {
    try {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
            return Result<ModelAsset>(ErrorCode::NotFound,
                                      "Model file not found: " + path.string());
        }

        const std::string ext = lowercase_extension(path);
        if (ext != ".glb" && ext != ".gltf") {
            return Result<ModelAsset>(ErrorCode::AssetError,
                                      "Unsupported model extension (expected .glb or .gltf): " +
                                          path.string());
        }

        tinygltf::Model gltf;
        tinygltf::TinyGLTF loader;
        std::string err;
        std::string warn;
        const bool ok = (ext == ".glb")
                            ? loader.LoadBinaryFromFile(&gltf, &err, &warn, path.string())
                            : loader.LoadASCIIFromFile(&gltf, &err, &warn, path.string());
        if (!ok) {
            return Result<ModelAsset>(ErrorCode::AssetError,
                                      "Failed to load glTF asset '" + path.string() +
                                          "': " + (err.empty() ? "invalid glTF data" : err));
        }

        ModelAsset asset;
        TextureImporter tex_importer(gltf);
        asset.materials.reserve(std::max<std::size_t>(gltf.materials.size(), 1u));
        for (const tinygltf::Material& src : gltf.materials) {
            MaterialData mat;
            mat.name = src.name;
            const auto& pbr = src.pbrMetallicRoughness;
            if (pbr.baseColorFactor.size() == 4) {
                mat.base_color_factor = {
                    static_cast<float>(pbr.baseColorFactor[0]),
                    static_cast<float>(pbr.baseColorFactor[1]),
                    static_cast<float>(pbr.baseColorFactor[2]),
                    static_cast<float>(pbr.baseColorFactor[3]),
                };
            }
            mat.metallic_factor = static_cast<float>(pbr.metallicFactor);
            mat.roughness_factor = static_cast<float>(pbr.roughnessFactor);
            if (src.emissiveFactor.size() == 3) {
                mat.emissive_factor = {
                    static_cast<float>(src.emissiveFactor[0]),
                    static_cast<float>(src.emissiveFactor[1]),
                    static_cast<float>(src.emissiveFactor[2]),
                };
            }
            mat.albedo_texture_index =
                tex_importer.import(pbr.baseColorTexture.index, true, asset.textures);
            mat.normal_texture_index =
                tex_importer.import(src.normalTexture.index, false, asset.textures);
            mat.metallic_roughness_texture_index =
                tex_importer.import(pbr.metallicRoughnessTexture.index, false, asset.textures);
            mat.double_sided = src.doubleSided;
            asset.materials.push_back(std::move(mat));
        }
        if (asset.materials.empty()) {
            MaterialData fallback;
            fallback.name = "default";
            asset.materials.push_back(std::move(fallback));
        }

        const int scene_idx =
            gltf.defaultScene >= 0 ? gltf.defaultScene : (gltf.scenes.empty() ? -1 : 0);
        if (scene_idx >= 0 && static_cast<std::size_t>(scene_idx) < gltf.scenes.size()) {
            const tinygltf::Scene& scene = gltf.scenes[static_cast<std::size_t>(scene_idx)];
            std::vector<bool> active_stack(gltf.nodes.size(), false);
            for (int root_node : scene.nodes) {
                const Status st =
                    traverse_node(gltf, root_node, math::mat4::identity(), active_stack, asset);
                if (!st.ok()) {
                    return Result<ModelAsset>(st.code(), st.message());
                }
            }
        } else {
            for (const tinygltf::Mesh& gltf_mesh : gltf.meshes) {
                for (const tinygltf::Primitive& prim : gltf_mesh.primitives) {
                    const std::uint32_t mat_idx =
                        (prim.material >= 0 &&
                         static_cast<std::size_t>(prim.material) < asset.materials.size())
                            ? static_cast<std::uint32_t>(prim.material)
                            : 0u;
                    MeshData mesh;
                    const Status st = extract_primitive(gltf, gltf_mesh, prim,
                                                        math::mat4::identity(), mat_idx, mesh);
                    if (!st.ok()) {
                        return Result<ModelAsset>(st.code(), st.message());
                    }
                    asset.meshes.push_back(std::move(mesh));
                }
            }
        }

        if (asset.meshes.empty()) {
            return Result<ModelAsset>(ErrorCode::AssetError,
                                      "glTF asset contains no triangle meshes: " + path.string());
        }

        asset.combined_collision = combine_collision_meshes(asset.meshes);
        return asset;
    } catch (const std::exception& ex) {
        return Result<ModelAsset>(ErrorCode::AssetError,
                                  std::string("Exception loading glTF asset: ") + ex.what());
    }
}

} // namespace aim::assets
