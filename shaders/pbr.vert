#version 460

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec4 in_tangent;
layout(location = 3) in vec2 in_uv;

struct GpuPointLight {
    vec4 pos_range;
    vec4 color_intensity;
};

layout(set = 0, binding = 0, std140) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 sun_dir_intensity;
    vec4 sun_color_point_count;
    vec4 sky_ambient_encode_srgb;
    vec4 ground_ambient_fog;
    GpuPointLight point_lights[8];
} u_frame;

layout(push_constant) uniform DrawPushConstants {
    mat4 model;
    vec4 tint_color;
    vec4 custom_params;
} pc;

layout(location = 0) out vec3 out_world_pos;
layout(location = 1) out vec3 out_world_normal;
layout(location = 2) out vec4 out_world_tangent;
layout(location = 3) out vec2 out_uv;
layout(location = 4) out vec3 out_local_pos;

vec3 safe_normalize(vec3 v, vec3 fallback) {
    float len_sq = dot(v, v);
    return (len_sq > 1e-12) ? (v * inversesqrt(len_sq)) : fallback;
}

void main() {
    vec4 world_pos = pc.model * vec4(in_position, 1.0);
    mat3 model_3x3 = mat3(pc.model);
    mat3 normal_mat = (abs(determinant(model_3x3)) > 1e-12) ? transpose(inverse(model_3x3)) : mat3(1.0);

    out_world_pos = world_pos.xyz;
    out_world_normal = safe_normalize(normal_mat * in_normal, vec3(0.0, 1.0, 0.0));
    out_world_tangent =
        vec4(safe_normalize(model_3x3 * in_tangent.xyz, vec3(1.0, 0.0, 0.0)), in_tangent.w);
    out_uv = in_uv;
    out_local_pos = in_position;

    gl_Position = u_frame.view_proj * world_pos;
}
