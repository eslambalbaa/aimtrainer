#include "scene_builder.hpp"

#include "core/content_catalog.hpp"
#include "core/target_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>

namespace aim::app {
namespace {

void fill_lighting_for_arena(std::string_view arena_id, EnvironmentLighting& out) {
    const ArenaSpecInfo& spec = arena_spec_or_default(arena_id);
    out.sun = spec.sun;
    out.sky_ambient = spec.sky_ambient;
    out.ground_ambient = spec.ground_ambient;
    out.clear_color = spec.clear_color;
    out.exposure = spec.exposure;
    out.fog_strength = spec.fog_strength;
    out.point_lights.clear();
    out.point_lights.reserve(spec.point_light_count + 1u);
    for (std::size_t i = 0; i < spec.point_light_count; ++i) {
        out.point_lights.push_back(spec.point_lights[i]);
    }
}

} // namespace

void SceneBuilder::update_viewmodel_dynamics(float dt_seconds, const InputSnapshot& input,
                                             bool in_game_hud, const LiveMetrics& metrics,
                                             std::span<const SimEvent> sim_events) noexcept {
    elapsed_s_ += dt_seconds;
    vm_recoil_ = std::max(0.0f, vm_recoil_ * std::exp(-16.0f * dt_seconds) - 0.15f * dt_seconds);
    vm_muzzle_flash_ = std::max(0.0f, vm_muzzle_flash_ - dt_seconds * 26.0f);

    const float target_sway_x =
        in_game_hud ? math::clamp(input.mouse_dx * 0.00018f, -0.025f, 0.025f) : 0.0f;
    const float target_sway_y =
        in_game_hud ? math::clamp(input.mouse_dy * 0.00018f, -0.020f, 0.020f) : 0.0f;
    const float sway_blend = std::min(1.0f, dt_seconds * 14.0f);
    vm_sway_x_ += (target_sway_x - vm_sway_x_) * sway_blend;
    vm_sway_y_ += (target_sway_y - vm_sway_y_) * sway_blend;

    const float target_reload = metrics.reloading ? 1.0f : 0.0f;
    vm_reload_tilt_ += (target_reload - vm_reload_tilt_) * std::min(1.0f, dt_seconds * 10.0f);

    const bool is_tracking_mode = metrics.mode == ScenarioMode::Tracking;
    for (const SimEvent& ev : sim_events) {
        if (ev.type == SimEvent::Type::ShotFired) {
            if (is_tracking_mode) {
                vm_recoil_ = std::min(0.35f, vm_recoil_ + 0.12f);
                vm_muzzle_flash_ = std::max(vm_muzzle_flash_, 0.45f);
            } else {
                vm_recoil_ = std::min(1.0f, vm_recoil_ + 0.85f);
                vm_muzzle_flash_ = 1.0f;
            }
        }
    }
}

const SceneFrame& SceneBuilder::build_scene_frame(const SceneAssetCache& assets,
                                                  const ISimulation& simulation,
                                                  const VideoConfig& video_cfg, UiScreen screen) {
    SceneFrame& frame = reusable_frame_;
    frame.opaque_instances.clear();
    frame.target_instances.clear();
    frame.viewmodel_instances.clear();
    frame.camera = simulation.camera();
    fill_lighting_for_arena(assets.active_arena_id(), frame.lighting);
    frame.viewmodel_fov_deg = video_cfg.viewmodel_fov_deg;
    frame.enable_taa_jitter = false;

    // Brief warm muzzle-flash light when firing with the weapon viewmodel visible.
    if (video_cfg.viewmodel_enabled && vm_muzzle_flash_ > 0.01f &&
        frame.lighting.point_lights.size() < 8u) {
        const CameraState& cam = frame.camera;
        const math::vec3 muzzle_pos =
            cam.position + cam.right() * 0.20f - cam.up() * 0.14f + cam.forward() * 0.85f;
        frame.lighting.point_lights.push_back(
            PointLight{muzzle_pos, 9.0f, {1.0f, 0.76f, 0.36f}, 18.0f * vm_muzzle_flash_});
    }

    if (const auto* arena_parts = assets.active_arena_parts(); arena_parts != nullptr) {
        frame.opaque_instances.reserve(arena_parts->size());
        for (const UploadedModelPart& part : *arena_parts) {
            RenderInstance inst;
            inst.mesh = part.mesh;
            inst.material = part.material;
            inst.model_matrix = math::mat4::identity();
            frame.opaque_instances.push_back(inst);
        }
    }

    const MaterialHandle default_target_material = assets.target_material();
    const auto targets = simulation.targets();
    for (const TargetSnapshot& t : targets) {
        const std::vector<UploadedModelPart>* model_parts = &assets.sphere_target_parts();
        math::vec3 visual_scale = t.transform.scale;

        if (t.mesh_override.valid()) {
            if (const auto* custom = assets.find_custom_model(t.mesh_override); custom != nullptr) {
                model_parts = custom;
            }
        } else if (t.shape == HitShapeType::Capsule) {
            model_parts = &assets.capsule_target_parts();
        }

        if (t.shape == HitShapeType::Capsule) {
            const float vertical = capsule_vertical_extent(t.half_height, t.radius);
            const float local_half_width = !model_parts->empty()
                                               ? model_parts->front().local_half_width
                                               : kFallbackCapsuleLocalHalfWidth;
            const float radial = capsule_visual_radial_scale(t.radius, local_half_width);
            visual_scale = {radial, vertical, radial};
        } else if (t.shape == HitShapeType::Sphere) {
            visual_scale = {t.radius, t.radius, t.radius};
        }

        const float hp_frac =
            should_display_health_bar(t.max_hp) ? math::saturate(t.hp / t.max_hp) : 1.0f;
        const math::mat4 model_mat =
            math::mat4::trs(t.transform.position, t.transform.rotation, visual_scale);

        for (const UploadedModelPart& part : *model_parts) {
            RenderInstance inst;
            inst.mesh = part.mesh;
            inst.material = part.material.valid() ? part.material : default_target_material;
            inst.model_matrix = model_mat;
            inst.tint_color = part.apply_target_tint ? t.color : math::vec4{1.0f, 1.0f, 1.0f, 1.0f};
            inst.hit_flash = t.hit_flash;
            inst.health_fraction = hp_frac;
            inst.rim_strength = part.has_albedo_texture ? 0.28f : 0.68f;
            frame.target_instances.push_back(inst);
        }
    }

    if (video_cfg.viewmodel_enabled &&
        (screen == UiScreen::InGameHud || screen == UiScreen::PauseOverlay)) {
        std::string_view active_weapon_id = video_cfg.viewmodel_weapon;
        const std::vector<UploadedModelPart>* vm_parts =
            assets.find_viewmodel(video_cfg.viewmodel_weapon, active_weapon_id);

        if (vm_parts != nullptr) {
            const CameraState& cam = frame.camera;
            const WeaponSpecInfo& wspec = weapon_spec_or_default(active_weapon_id);

            const float idle_bob_x = std::sin(elapsed_s_ * 1.85f) * 0.0022f;
            const float idle_bob_y = std::cos(elapsed_s_ * 3.70f) * 0.0018f;

            const float recoil_back = vm_recoil_ * wspec.recoil_back;
            const float recoil_pitch = vm_recoil_ * wspec.recoil_pitch;
            const float reload_drop = vm_reload_tilt_ * 0.09f;

            const math::vec3 vm_pos =
                cam.position + cam.right() * (wspec.right_offset + idle_bob_x - vm_sway_x_) -
                cam.up() * (wspec.down_offset - idle_bob_y + vm_sway_y_ + reload_drop) +
                cam.forward() * (wspec.forward_offset - recoil_back);

            // Slight natural inward cant + recoil pitch + sway + reload roll.
            const math::quat local_rot = math::quat::from_euler_yxz(
                0.035f - vm_sway_x_ * 1.2f,
                recoil_pitch - vm_sway_y_ * 1.2f - vm_reload_tilt_ * 0.35f,
                -vm_reload_tilt_ * 0.42f - vm_sway_x_ * 1.8f);
            const math::quat vm_rot = cam.orientation() * local_rot;
            const math::mat4 vm_mat =
                math::mat4::trs(vm_pos, vm_rot, {wspec.scale, wspec.scale, wspec.scale});

            for (const UploadedModelPart& part : *vm_parts) {
                RenderInstance inst;
                inst.mesh = part.mesh;
                inst.material = part.material;
                inst.model_matrix = vm_mat;
                frame.viewmodel_instances.push_back(inst);
            }
        }
    }

    return frame;
}

void SceneBuilder::reset() {
    elapsed_s_ = 0.0f;
    vm_recoil_ = 0.0f;
    vm_muzzle_flash_ = 0.0f;
    vm_sway_x_ = 0.0f;
    vm_sway_y_ = 0.0f;
    vm_reload_tilt_ = 0.0f;
    reusable_frame_.lighting.point_lights.clear();
    reusable_frame_.opaque_instances.clear();
    reusable_frame_.target_instances.clear();
    reusable_frame_.viewmodel_instances.clear();
}

} // namespace aim::app
