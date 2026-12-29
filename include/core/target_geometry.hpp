#pragma once

#include <algorithm>

namespace aim {

inline constexpr float kMinCapsuleVerticalExtent = 0.1f;
inline constexpr float kMinCapsuleVisualRadius = 0.05f;
inline constexpr float kHeadshotHeightFraction = 0.82f;
inline constexpr float kHeadshotRadiusFraction = 0.20f;
inline constexpr float kMinHeadshotRadius = 0.08f;

// Local horizontal half-width of target_bot.glb vs procedural fallback capsule geometry.
inline constexpr float kHumanoidBotLocalHalfWidth = 0.492f;
inline constexpr float kFallbackCapsuleLocalHalfWidth = 0.42f;

// Targets with max_hp >= this threshold (e.g. high-HP tracking dummies) hide the health bar.
inline constexpr float kHideHealthBarHpThreshold = 500.0f;

[[nodiscard]] inline constexpr float capsule_vertical_extent(float half_height,
                                                             float radius) noexcept {
    return std::max(kMinCapsuleVerticalExtent, half_height + radius);
}

[[nodiscard]] inline constexpr float headshot_local_y_offset(float half_height,
                                                             float radius) noexcept {
    return kHeadshotHeightFraction * capsule_vertical_extent(half_height, radius);
}

[[nodiscard]] inline constexpr float headshot_local_radius(float half_height,
                                                           float radius) noexcept {
    return std::max(kMinHeadshotRadius,
                    kHeadshotRadiusFraction * capsule_vertical_extent(half_height, radius));
}

[[nodiscard]] inline constexpr float capsule_visual_radial_scale(float radius,
                                                                 float local_half_width) noexcept {
    const float safe_half_width = local_half_width > kMinCapsuleVisualRadius
                                      ? local_half_width
                                      : kFallbackCapsuleLocalHalfWidth;
    return std::max(kMinCapsuleVisualRadius, radius) / safe_half_width;
}

[[nodiscard]] inline constexpr bool should_display_health_bar(float max_hp) noexcept {
    return max_hp > 1.0f && max_hp < kHideHealthBarHpThreshold;
}

} // namespace aim
