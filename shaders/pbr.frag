#version 460

layout(location = 0) in vec3 in_world_pos;
layout(location = 1) in vec3 in_world_normal;
layout(location = 2) in vec4 in_world_tangent;
layout(location = 3) in vec2 in_uv;
layout(location = 4) in vec3 in_local_pos;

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
    vec4 ground_ambient;
    GpuPointLight point_lights[8];
} u_frame;

layout(set = 1, binding = 0, std140) uniform MaterialUniforms {
    vec4 base_color_factor;
    vec4 emissive_metallic;
    vec4 roughness_flags;
} u_mat;

layout(set = 1, binding = 1) uniform sampler2D u_albedo_tex;
layout(set = 1, binding = 2) uniform sampler2D u_normal_tex;
layout(set = 1, binding = 3) uniform sampler2D u_mr_tex;

layout(push_constant) uniform DrawPushConstants {
    mat4 model;
    vec4 tint_color;
    vec4 hit_flash_hp;
} pc;

layout(location = 0) out vec4 out_color;

const float kPi = 3.14159265359;

vec3 safe_normalize(vec3 v, vec3 fallback) {
    float len_sq = dot(v, v);
    return (len_sq > 1e-12) ? (v * inversesqrt(len_sq)) : fallback;
}

float distribution_ggx(vec3 n, vec3 h, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float ndh = max(dot(n, h), 0.0);
    float denom = (ndh * ndh) * (a2 - 1.0) + 1.0;
    return a2 / max(kPi * denom * denom, 1e-6);
}

float geometry_schlick_ggx(float ndv, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) * 0.125;
    return ndv / max(ndv * (1.0 - k) + k, 1e-6);
}

float geometry_smith(vec3 n, vec3 v, vec3 l, float roughness) {
    float ndv = max(dot(n, v), 0.0);
    float ndl = max(dot(n, l), 0.0);
    return geometry_schlick_ggx(ndv, roughness) * geometry_schlick_ggx(ndl, roughness);
}

vec3 fresnel_schlick(float cos_theta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
}

vec3 eval_pbr_light(vec3 n, vec3 v, vec3 l, vec3 radiance, vec3 albedo, float metallic,
                    float roughness, vec3 f0) {
    float ndl = max(dot(n, l), 0.0);
    if (ndl <= 0.0) {
        return vec3(0.0);
    }
    vec3 h = safe_normalize(v + l, n);
    float d = distribution_ggx(n, h, roughness);
    float g = geometry_smith(n, v, l, roughness);
    vec3 f = fresnel_schlick(max(dot(h, v), 0.0), f0);

    float ndv = max(dot(n, v), 0.0);
    vec3 spec = (d * g * f) / max(4.0 * ndv * ndl, 1e-5);
    vec3 kd = (vec3(1.0) - f) * (1.0 - metallic);
    return (kd * albedo / kPi + spec) * radiance * ndl;
}

float grid_line_factor(vec2 coord, float cell_size, float line_width) {
    vec2 scaled = coord / cell_size;
    vec2 deriv = max(fwidth(scaled), vec2(1e-4));
    vec2 grid = abs(fract(scaled - 0.5) - 0.5) / (deriv * line_width);
    float line = min(grid.x, grid.y);
    float raw = 1.0 - clamp(line, 0.0, 1.0);
    // Attenuate lines that become sub-pixel at steep grazing angles to eliminate shimmer.
    float filter_fade = clamp(1.0 - max(deriv.x, deriv.y) * 1.4, 0.0, 1.0);
    return raw * filter_fade;
}

vec3 apply_procedural_arena_grid(vec3 base_albedo, vec3 world_pos, vec3 world_normal,
                                 float cam_dist, float ndv) {
    vec3 an = abs(world_normal);
    vec2 planar = (an.y > 0.5) ? world_pos.xz : ((an.x > 0.5) ? world_pos.zy : world_pos.xy);
    float minor = grid_line_factor(planar, 1.0, 1.10);
    float major = grid_line_factor(planar, 4.0, 1.55);

    float dist_fade = 1.0 - smoothstep(5.5, 30.0, cam_dist);
    float angle_fade = pow(max(clamp(ndv, 0.0, 1.0), 1e-5), 0.35);
    float visibility = dist_fade * mix(0.25, 1.0, angle_fade);

    // Subtle matte checker variation per 4m bay panel for clean spatial depth cues.
    vec2 tile = floor(planar / 4.0);
    float checker = mod(tile.x + tile.y, 2.0);
    vec3 panel_albedo = base_albedo * mix(0.94, 1.05, checker);

    vec3 minor_col = panel_albedo * 1.28 + vec3(0.012, 0.016, 0.022);
    vec3 major_col = panel_albedo * 1.65 + vec3(0.028, 0.048, 0.062);

    vec3 shaded = mix(panel_albedo, minor_col, minor * 0.40 * visibility);
    shaded = mix(shaded, major_col, major * 0.72 * visibility);
    return shaded;
}

float arena_contact_ao(vec3 world_pos, vec3 world_normal) {
    // Grounding shadow along floor-wall seams, wall corners, and ceiling junction.
    float floor_seam = smoothstep(0.0, 0.95, world_pos.y);
    float ceil_seam = 1.0 - smoothstep(10.6, 12.0, world_pos.y);
    float wall_x = 1.0 - smoothstep(10.2, 12.0, abs(world_pos.x));
    float wall_z = 1.0 - smoothstep(12.2, 14.0, abs(world_pos.z));

    float ao = 1.0;
    if (abs(world_normal.y) > 0.5) {
        ao *= mix(0.68, 1.0, wall_x * wall_z);
    } else {
        ao *= mix(0.66, 1.0, floor_seam);
        ao *= mix(0.76, 1.0, ceil_seam);
        ao *= mix(0.76, 1.0, max(wall_x, wall_z));
    }
    return ao;
}

vec3 aces_tonemap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 linear_to_srgb(vec3 c) {
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(max(c, vec3(1e-5)), vec3(1.0 / 2.4)) - 0.055;
    return mix(lo, hi, step(vec3(0.0031308), c));
}

void main() {
    vec4 albedo_sample = texture(u_albedo_tex, in_uv);
    vec4 base_rgba = albedo_sample * u_mat.base_color_factor * pc.tint_color;
    vec3 albedo = base_rgba.rgb;

    vec4 mr_sample = texture(u_mr_tex, in_uv);
    float metallic = clamp(u_mat.emissive_metallic.w * mr_sample.b, 0.0, 1.0);
    float roughness = clamp(u_mat.roughness_flags.x * mr_sample.g, 0.06, 1.0);

    vec3 n = safe_normalize(in_world_normal, vec3(0.0, 1.0, 0.0));
    if (u_mat.roughness_flags.z > 0.5) {
        vec3 t_ortho = in_world_tangent.xyz - n * dot(in_world_tangent.xyz, n);
        if (dot(t_ortho, t_ortho) > 1e-8) {
            vec3 t = normalize(t_ortho);
            vec3 b = cross(n, t) * in_world_tangent.w;
            vec3 map_n = texture(u_normal_tex, in_uv).xyz * 2.0 - 1.0;
            n = safe_normalize(mat3(t, b, n) * map_n, n);
        }
    }

    vec3 to_cam = u_frame.camera_pos_exposure.xyz - in_world_pos;
    float cam_dist = length(to_cam);
    vec3 v = to_cam / max(cam_dist, 1e-5);
    float ndv = max(dot(n, v), 0.0);

    bool is_target = pc.hit_flash_hp.z > 0.5;
    float hp_frac = clamp(pc.hit_flash_hp.y, 0.0, 1.0);

    if (u_mat.roughness_flags.y > 0.5) {
        albedo = apply_procedural_arena_grid(albedo, in_world_pos, n, cam_dist, ndv);
    }

    // Shift damaged multi-HP target albedo smoothly toward amber/crimson for instant readability.
    if (is_target && hp_frac < 0.995) {
        vec3 dmg_tint = mix(vec3(1.0, 0.20, 0.16), vec3(1.0, 0.76, 0.18), hp_frac);
        albedo = mix(albedo, dmg_tint, (1.0 - hp_frac) * 0.65);
    }

    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    vec3 lo = vec3(0.0);

    // Primary directional key light.
    vec3 sun_l = safe_normalize(-u_frame.sun_dir_intensity.xyz, vec3(0.0, 1.0, 0.0));
    vec3 sun_radiance = u_frame.sun_color_point_count.rgb * u_frame.sun_dir_intensity.w;
    lo += eval_pbr_light(n, v, sun_l, sun_radiance, albedo, metallic, roughness, f0);

    // Cool opposite fill light so shadowed sides of targets preserve clear 3D curvature.
    vec3 fill_l = normalize(vec3(0.45, 0.35, 0.82));
    vec3 fill_rad = vec3(0.42, 0.54, 0.72) * 0.65;
    lo += eval_pbr_light(n, v, fill_l, fill_rad, albedo, metallic, roughness, f0);

    // Local arena point lights with smooth range windowing.
    int light_count = clamp(int(u_frame.sun_color_point_count.w + 0.5), 0, 8);
    for (int i = 0; i < light_count; ++i) {
        vec3 to_light = u_frame.point_lights[i].pos_range.xyz - in_world_pos;
        float dist = length(to_light);
        float range = max(u_frame.point_lights[i].pos_range.w, 0.001);
        if (dist < range) {
            vec3 l = to_light / max(dist, 1e-5);
            float ratio = dist / range;
            float r2 = ratio * ratio;
            float smooth_win = clamp(1.0 - r2 * r2, 0.0, 1.0);
            float atten = (smooth_win * smooth_win) / (dist * dist + 1.0);
            vec3 rad = u_frame.point_lights[i].color_intensity.rgb *
                       u_frame.point_lights[i].color_intensity.w * atten;
            lo += eval_pbr_light(n, v, l, rad, albedo, metallic, roughness, f0);
        }
    }

    // Hemisphere ambient lighting + arena contact grounding AO.
    float ao = is_target ? 1.0 : arena_contact_ao(in_world_pos, n);
    float hemi = n.y * 0.5 + 0.5;
    vec3 ambient_irrad =
        mix(u_frame.ground_ambient.rgb, u_frame.sky_ambient_encode_srgb.rgb, hemi) * ao;
    vec3 fresnel_amb = fresnel_schlick(ndv, f0);
    vec3 diffuse_amb = (1.0 - fresnel_amb) * (1.0 - metallic) * albedo * ambient_irrad;
    vec3 spec_amb = fresnel_amb * ambient_irrad * (1.0 - roughness * 0.70);

    vec3 emissive = u_mat.emissive_metallic.rgb;

    if (is_target) {
        // Subtle Fresnel rim outline separates targets cleanly from dark matte walls.
        float rim = pow(max(clamp(1.0 - ndv, 0.0, 1.0), 1e-5), 2.7);
        vec3 rim_col = mix(albedo, vec3(0.95, 0.98, 1.0), 0.45);
        emissive += rim_col * (rim * 0.72);

        // Diegetic horizontal HP level band on damaged targets (local Y in [-1, 1]).
        if (hp_frac < 0.995) {
            float norm_y = clamp(in_local_pos.y * 0.5 + 0.5, 0.0, 1.0);
            float bar_edge = 1.0 - smoothstep(0.0, 0.06, abs(norm_y - hp_frac));
            vec3 hp_col = mix(vec3(1.0, 0.22, 0.16), vec3(0.15, 0.95, 0.65), hp_frac);
            emissive += hp_col * (bar_edge * 1.1);
        }

        // Crisp white-gold hit flash pulse.
        float hit_flash = clamp(pc.hit_flash_hp.x, 0.0, 1.0);
        if (hit_flash > 0.001) {
            emissive += mix(albedo, vec3(1.0, 0.96, 0.80), 0.75) * (hit_flash * 2.6);
        }
    }

    vec3 hdr = diffuse_amb + spec_amb + lo + emissive;

    // Gentle atmospheric depth fog on arena geometry to separate foreground targets from walls.
    if (!is_target) {
        float fog_t = smoothstep(8.0, 34.0, cam_dist) * 0.30;
        vec3 fog_color = mix(u_frame.ground_ambient.rgb, u_frame.sky_ambient_encode_srgb.rgb, 0.42);
        hdr = mix(hdr, fog_color, fog_t);
    }

    vec3 mapped = aces_tonemap(hdr * max(u_frame.camera_pos_exposure.w, 0.01));

    // Only encode sRGB manually if swapchain format is UNORM rather than SRGB.
    if (u_frame.sky_ambient_encode_srgb.w > 0.5) {
        mapped = linear_to_srgb(mapped);
    }

    out_color = vec4(mapped, base_rgba.a);
}
