#include "core/i_movement.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aim {
namespace {

constexpr float kFallbackSpeed = 1.5f;
constexpr float kFallbackDirectionChangeS = 0.5f;

class Rng {
public:
    void seed(std::uint64_t value) { engine_.seed(value); }

    float uniform(float lo, float hi) {
        if (hi <= lo) {
            return lo;
        }
        std::uniform_real_distribution<float> dist(lo, hi);
        return dist(engine_);
    }

    bool coin_flip() { return (engine_() & 1ull) != 0ull; }

private:
    std::mt19937_64 engine_{};
};

void effective_speed_range(const MovementParams& params, float& lo, float& hi) {
    lo = std::max(0.0f, std::min(params.speed_min, params.speed_max));
    hi = std::max(0.0f, std::max(params.speed_min, params.speed_max));
    if (hi <= math::kEpsilon) {
        lo = kFallbackSpeed;
        hi = kFallbackSpeed;
    }
}

void effective_switch_range(float a, float b, float& lo, float& hi) {
    lo = std::max(0.0f, std::min(a, b));
    hi = std::max(0.0f, std::max(a, b));
    if (hi <= math::kEpsilon) {
        lo = kFallbackDirectionChangeS;
        hi = kFallbackDirectionChangeS;
    }
}

void clamp_position(math::vec3& position, const math::AABB& bounds) {
    if (!bounds.valid()) {
        return;
    }
    position.x = math::clamp(position.x, bounds.min.x, bounds.max.x);
    position.y = math::clamp(position.y, bounds.min.y, bounds.max.y);
    position.z = math::clamp(position.z, bounds.min.z, bounds.max.z);
}

class StaticMovement final : public IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "static"; }

    void reset(TargetKinematics& state, const MovementParams&, const MovementBounds& bounds,
               std::uint64_t) override {
        state.velocity = {};
        state.age_seconds = 0.0f;
        clamp_position(state.position, bounds.world_bounds);
    }

    void update(TargetKinematics& state, float dt_seconds, const MovementParams&,
                const MovementBounds& bounds) override {
        if (std::isfinite(dt_seconds) && dt_seconds > 0.0f) {
            state.age_seconds += dt_seconds;
        }
        state.velocity = {};
        clamp_position(state.position, bounds.world_bounds);
    }
};

class StrafeMovement final : public IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "strafe"; }

    void reset(TargetKinematics& state, const MovementParams& params, const MovementBounds& bounds,
               std::uint64_t rng_seed) override {
        rng_.seed(rng_seed);
        float speed_lo = 0.0f;
        float speed_hi = 0.0f;
        effective_speed_range(params, speed_lo, speed_hi);
        speed_ = rng_.uniform(speed_lo, speed_hi);
        direction_ = rng_.coin_flip() ? 1.0f : -1.0f;

        float timer_lo = 0.0f;
        float timer_hi = 0.0f;
        effective_switch_range(params.direction_change_min_s, params.direction_change_max_s,
                               timer_lo, timer_hi);
        timer_ = rng_.uniform(timer_lo, timer_hi);

        state.age_seconds = 0.0f;
        state.velocity = {direction_ * speed_, 0.0f, 0.0f};
        clamp_position(state.position, bounds.world_bounds);
    }

    void update(TargetKinematics& state, float dt_seconds, const MovementParams& params,
                const MovementBounds& bounds) override {
        if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
            return;
        }
        state.age_seconds += dt_seconds;

        timer_ -= dt_seconds;
        if (timer_ <= 0.0f) {
            float speed_lo = 0.0f;
            float speed_hi = 0.0f;
            effective_speed_range(params, speed_lo, speed_hi);
            speed_ = rng_.uniform(speed_lo, speed_hi);
            direction_ = rng_.coin_flip() ? 1.0f : -1.0f;

            float timer_lo = 0.0f;
            float timer_hi = 0.0f;
            effective_switch_range(params.direction_change_min_s, params.direction_change_max_s,
                                   timer_lo, timer_hi);
            timer_ = rng_.uniform(timer_lo, timer_hi);
        }

        const math::vec3 target_velocity{direction_ * speed_, 0.0f, 0.0f};
        const float acceleration = std::max(0.0f, params.acceleration);
        const math::vec3 delta = target_velocity - state.velocity;
        const float delta_len = math::length(delta);
        const float max_delta = acceleration * dt_seconds;
        if (acceleration <= 0.0f || delta_len <= max_delta) {
            state.velocity = target_velocity;
        } else {
            state.velocity += delta * (max_delta / delta_len);
        }
        state.velocity.y = 0.0f;
        state.velocity.z = 0.0f;
        state.position += state.velocity * dt_seconds;

        const math::AABB& box = bounds.world_bounds;
        if (box.valid()) {
            if (state.position.x < box.min.x) {
                state.position.x = box.min.x;
                if (state.velocity.x < 0.0f) {
                    state.velocity.x = -state.velocity.x;
                }
                direction_ = 1.0f;
            } else if (state.position.x > box.max.x) {
                state.position.x = box.max.x;
                if (state.velocity.x > 0.0f) {
                    state.velocity.x = -state.velocity.x;
                }
                direction_ = -1.0f;
            }
            state.position.y = math::clamp(state.position.y, box.min.y, box.max.y);
            state.position.z = math::clamp(state.position.z, box.min.z, box.max.z);
        }
    }

private:
    Rng rng_;
    float speed_ = 0.0f;
    float direction_ = 1.0f;
    float timer_ = 0.0f;
};

class BounceMovement final : public IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "bounce"; }

    void reset(TargetKinematics& state, const MovementParams& params, const MovementBounds& bounds,
               std::uint64_t rng_seed) override {
        rng_.seed(rng_seed);

        float speed_lo = 0.0f;
        float speed_hi = 0.0f;
        effective_speed_range(params, speed_lo, speed_hi);
        const float horizontal_speed = rng_.uniform(speed_lo, speed_hi);
        const float angle = rng_.uniform(0.0f, math::kTwoPi);
        state.velocity.x = std::cos(angle) * horizontal_speed;
        state.velocity.z = std::sin(angle) * horizontal_speed;

        const math::AABB& box = bounds.world_bounds;
        const float room_height = box.valid() ? std::max(box.max.y - box.min.y, 0.5f) : 3.0f;
        const float apex = params.amplitude > math::kEpsilon
                               ? std::clamp(params.amplitude * rng_.uniform(0.75f, 1.0f), 0.3f,
                                            std::max(0.3f, room_height * 0.85f))
                               : std::max(0.3f, room_height * rng_.uniform(0.25f, 0.55f));
        const float launch_gravity = std::max(params.gravity, 0.1f);
        state.velocity.y = std::sqrt(2.0f * launch_gravity * apex);

        state.age_seconds = 0.0f;
        clamp_position(state.position, box);
    }

    void update(TargetKinematics& state, float dt_seconds, const MovementParams& params,
                const MovementBounds& bounds) override {
        if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
            return;
        }
        state.age_seconds += dt_seconds;

        const float gravity = std::max(0.0f, params.gravity);
        state.velocity.y -= gravity * dt_seconds;
        state.position += state.velocity * dt_seconds;

        const math::AABB& box = bounds.world_bounds;
        if (!box.valid()) {
            return;
        }
        const float restitution = math::clamp(params.restitution, 0.0f, 1.5f);

        if (state.position.y < box.min.y) {
            state.position.y = box.min.y;
            if (state.velocity.y < 0.0f) {
                state.velocity.y = -state.velocity.y * restitution;
            }
        } else if (state.position.y > box.max.y) {
            state.position.y = box.max.y;
            if (state.velocity.y > 0.0f) {
                state.velocity.y = -state.velocity.y * restitution;
            }
        }

        if (state.position.x < box.min.x) {
            state.position.x = box.min.x;
            if (state.velocity.x < 0.0f) {
                state.velocity.x = -state.velocity.x * restitution;
            }
        } else if (state.position.x > box.max.x) {
            state.position.x = box.max.x;
            if (state.velocity.x > 0.0f) {
                state.velocity.x = -state.velocity.x * restitution;
            }
        }

        if (state.position.z < box.min.z) {
            state.position.z = box.min.z;
            if (state.velocity.z < 0.0f) {
                state.velocity.z = -state.velocity.z * restitution;
            }
        } else if (state.position.z > box.max.z) {
            state.position.z = box.max.z;
            if (state.velocity.z > 0.0f) {
                state.velocity.z = -state.velocity.z * restitution;
            }
        }
    }

private:
    Rng rng_;
};

class SineOrbitMovement final : public IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "sine_orbit"; }

    void reset(TargetKinematics& state, const MovementParams& params, const MovementBounds& bounds,
               std::uint64_t rng_seed) override {
        rng_.seed(rng_seed);
        phase_ = rng_.uniform(0.0f, math::kTwoPi);
        const math::AABB& box = bounds.world_bounds;
        const float requested_radius = std::max(
            0.0f, params.orbit_radius > math::kEpsilon ? params.orbit_radius : params.amplitude);
        if (box.valid()) {
            const math::vec3 center = box.center();
            const math::vec3 ext = box.extents();
            center_x_ = center.x;
            center_z_ = center.z;
            base_y_ = center.y;
            radius_x_ = std::min(requested_radius, ext.x);
            radius_z_ = std::min(requested_radius, ext.z);
            vertical_amplitude_ = std::min(std::max(0.0f, params.vertical_amplitude), ext.y);
        } else {
            center_x_ = bounds.player_position.x;
            center_z_ = bounds.player_position.z;
            base_y_ = state.position.y;
            radius_x_ = requested_radius;
            radius_z_ = requested_radius;
            vertical_amplitude_ = std::max(0.0f, params.vertical_amplitude);
        }
        frequency_ = std::max(0.0f, params.frequency_hz);

        state.age_seconds = 0.0f;
        state.position = sample_position(0.0f, box);
        const float omega = math::kTwoPi * frequency_;
        state.velocity = {
            -radius_x_ * omega * std::sin(phase_),
            vertical_amplitude_ * 2.0f * omega * std::cos(2.0f * phase_),
            radius_z_ * omega * std::cos(phase_),
        };
    }

    void update(TargetKinematics& state, float dt_seconds, const MovementParams&,
                const MovementBounds& bounds) override {
        if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
            return;
        }
        state.age_seconds += dt_seconds;
        const math::vec3 previous = state.position;
        const math::vec3 next = sample_position(state.age_seconds, bounds.world_bounds);
        state.position = next;
        if (dt_seconds > math::kEpsilon) {
            state.velocity = (next - previous) / dt_seconds;
        }
    }

private:
    math::vec3 sample_position(float time_s, const math::AABB& bounds) const {
        const float angle = phase_ + math::kTwoPi * frequency_ * time_s;
        math::vec3 position{
            center_x_ + radius_x_ * std::cos(angle),
            base_y_ + vertical_amplitude_ * std::sin(2.0f * angle),
            center_z_ + radius_z_ * std::sin(angle),
        };
        clamp_position(position, bounds);
        return position;
    }

    Rng rng_;
    float phase_ = 0.0f;
    float base_y_ = 0.0f;
    float center_x_ = 0.0f;
    float center_z_ = 0.0f;
    float radius_x_ = 0.0f;
    float radius_z_ = 0.0f;
    float frequency_ = 0.0f;
    float vertical_amplitude_ = 0.0f;
};

// Realistic tactical FPS A-D strafing with unpredictable crouch-dips and speed bursts.
class CrouchStrafeMovement final : public IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "crouch_strafe"; }

    void reset(TargetKinematics& state, const MovementParams& params, const MovementBounds& bounds,
               std::uint64_t rng_seed) override {
        rng_.seed(rng_seed);
        const float crouch_depth =
            params.vertical_amplitude > math::kEpsilon ? params.vertical_amplitude : 0.34f;
        const math::AABB& box = bounds.world_bounds;
        if (box.valid()) {
            const float headroom = std::min(crouch_depth, std::max(0.0f, box.max.y - box.min.y));
            base_y_ =
                math::clamp(std::max(state.position.y, box.min.y + headroom), box.min.y, box.max.y);
            state.position.y = base_y_;
        } else {
            base_y_ = state.position.y;
        }
        crouch_offset_ = 0.0f;
        crouching_ = false;
        crouch_timer_ = rng_.uniform(0.6f, 1.8f);
        pick_next_strafe(params);
        state.age_seconds = 0.0f;
        state.velocity = {direction_ * speed_, 0.0f, 0.0f};
        clamp_position(state.position, box);
    }

    void update(TargetKinematics& state, float dt_seconds, const MovementParams& params,
                const MovementBounds& bounds) override {
        if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
            return;
        }
        state.age_seconds += dt_seconds;

        strafe_timer_ -= dt_seconds;
        if (strafe_timer_ <= 0.0f) {
            pick_next_strafe(params);
        }

        crouch_timer_ -= dt_seconds;
        if (crouch_timer_ <= 0.0f) {
            crouching_ = !crouching_;
            crouch_timer_ = crouching_ ? rng_.uniform(0.28f, 0.65f) : rng_.uniform(0.65f, 1.75f);
        }

        const float crouch_depth =
            params.vertical_amplitude > math::kEpsilon ? params.vertical_amplitude : 0.34f;
        const float target_crouch = crouching_ ? -crouch_depth : 0.0f;
        constexpr float kCrouchRate = 10.0f;
        const float blend = 1.0f - std::exp(-kCrouchRate * dt_seconds);
        crouch_offset_ += (target_crouch - crouch_offset_) * blend;

        const float eff_speed = crouching_ ? (speed_ * 0.52f) : speed_;
        const math::vec3 target_vel{direction_ * eff_speed, 0.0f, 0.0f};
        const float accel = std::max(0.0f, params.acceleration);
        const math::vec3 delta = target_vel - state.velocity;
        const float delta_len = math::length(delta);
        const float max_delta = accel * dt_seconds;
        if (accel <= 0.0f || delta_len <= max_delta) {
            state.velocity = target_vel;
        } else {
            state.velocity += delta * (max_delta / delta_len);
        }
        state.velocity.y = 0.0f;
        state.velocity.z = 0.0f;
        state.position.x += state.velocity.x * dt_seconds;
        state.position.y = base_y_ + crouch_offset_;

        const math::AABB& box = bounds.world_bounds;
        if (box.valid()) {
            if (state.position.x < box.min.x) {
                state.position.x = box.min.x;
                state.velocity.x = std::fabs(state.velocity.x);
                direction_ = 1.0f;
            } else if (state.position.x > box.max.x) {
                state.position.x = box.max.x;
                state.velocity.x = -std::fabs(state.velocity.x);
                direction_ = -1.0f;
            }
            state.position.y = math::clamp(state.position.y, box.min.y, box.max.y);
            state.position.z = math::clamp(state.position.z, box.min.z, box.max.z);
        }
    }

private:
    void pick_next_strafe(const MovementParams& params) {
        float speed_lo = 0.0f, speed_hi = 0.0f;
        effective_speed_range(params, speed_lo, speed_hi);
        speed_ = rng_.uniform(speed_lo, speed_hi);
        direction_ = rng_.coin_flip() ? 1.0f : -1.0f;

        float t_lo = 0.0f, t_hi = 0.0f;
        effective_switch_range(params.direction_change_min_s, params.direction_change_max_s, t_lo,
                               t_hi);
        strafe_timer_ = rng_.uniform(t_lo, t_hi);
    }

    Rng rng_;
    float base_y_ = 1.2f;
    float crouch_offset_ = 0.0f;
    bool crouching_ = false;
    float crouch_timer_ = 1.0f;
    float speed_ = 3.5f;
    float direction_ = 1.0f;
    float strafe_timer_ = 0.5f;
};

// Tactical shoulder/jiggle-peek bot: darts rapidly between anchor and peek exposure point.
class JigglePeekMovement final : public IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "jiggle_peek"; }

    void reset(TargetKinematics& state, const MovementParams& params, const MovementBounds& bounds,
               std::uint64_t rng_seed) override {
        rng_.seed(rng_seed);
        clamp_position(state.position, bounds.world_bounds);
        anchor_x_ = state.position.x;
        peek_dist_ = params.amplitude > math::kEpsilon ? params.amplitude : 1.6f;
        peek_dir_ = pick_valid_peek_dir(bounds.world_bounds);
        exposed_ = false;
        hold_timer_ = rng_.uniform(0.15f, 0.45f);
        state.age_seconds = 0.0f;
        state.velocity = {};
    }

    void update(TargetKinematics& state, float dt_seconds, const MovementParams& params,
                const MovementBounds& bounds) override {
        if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
            return;
        }
        state.age_seconds += dt_seconds;

        float speed_lo = 0.0f;
        float speed_hi = 0.0f;
        effective_speed_range(params, speed_lo, speed_hi);
        const float move_speed = std::max(3.0f, 0.5f * (speed_lo + speed_hi));

        const math::AABB& box = bounds.world_bounds;
        float target_x = exposed_ ? (anchor_x_ + peek_dir_ * peek_dist_) : anchor_x_;
        if (box.valid()) {
            target_x = math::clamp(target_x, box.min.x, box.max.x);
        }
        const float dx = target_x - state.position.x;
        if (std::fabs(dx) > 0.04f) {
            const float dir = dx >= 0.0f ? 1.0f : -1.0f;
            const float target_vx = dir * move_speed;
            const float accel = std::max(0.0f, params.acceleration);
            if (accel <= math::kEpsilon) {
                state.velocity.x = target_vx;
            } else {
                const float dv = target_vx - state.velocity.x;
                const float max_dv = accel * dt_seconds;
                state.velocity.x += math::clamp(dv, -max_dv, max_dv);
            }
            const float step = state.velocity.x * dt_seconds;
            if ((dx > 0.0f && step >= dx) || (dx < 0.0f && step <= dx)) {
                state.position.x = target_x;
                state.velocity = {};
            } else {
                state.position.x += step;
                state.velocity.y = 0.0f;
                state.velocity.z = 0.0f;
            }
        } else {
            state.position.x = target_x;
            state.velocity = {};
            hold_timer_ -= dt_seconds;
            if (hold_timer_ <= 0.0f) {
                exposed_ = !exposed_;
                if (!exposed_) {
                    peek_dir_ = pick_valid_peek_dir(box);
                }
                float t_lo = 0.0f;
                float t_hi = 0.0f;
                effective_switch_range(params.direction_change_min_s, params.direction_change_max_s,
                                       t_lo, t_hi);
                hold_timer_ = rng_.uniform(t_lo, t_hi);
            }
        }
        clamp_position(state.position, box);
    }

private:
    float pick_valid_peek_dir(const math::AABB& box) {
        if (!box.valid()) {
            return rng_.coin_flip() ? 1.0f : -1.0f;
        }
        const float room_pos = box.max.x - anchor_x_;
        const float room_neg = anchor_x_ - box.min.x;
        if (room_pos < 0.25f && room_neg >= 0.25f) {
            return -1.0f;
        }
        if (room_neg < 0.25f && room_pos >= 0.25f) {
            return 1.0f;
        }
        return rng_.coin_flip() ? 1.0f : -1.0f;
    }

    Rng rng_;
    float anchor_x_ = 0.0f;
    float peek_dir_ = 1.0f;
    float peek_dist_ = 1.6f;
    bool exposed_ = false;
    float hold_timer_ = 0.35f;
};

// High-arc parabolic launcher for vertical flicks and aerial tracking ("Popcorn" drills).
class PopcornMovement final : public IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "popcorn"; }

    void reset(TargetKinematics& state, const MovementParams& params, const MovementBounds& bounds,
               std::uint64_t rng_seed) override {
        rng_.seed(rng_seed);
        state.age_seconds = 0.0f;
        launch(state, params, bounds);
    }

    void update(TargetKinematics& state, float dt_seconds, const MovementParams& params,
                const MovementBounds& bounds) override {
        if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
            return;
        }
        state.age_seconds += dt_seconds;
        const float gravity = std::max(params.gravity, 2.0f);
        state.velocity.y -= gravity * dt_seconds;
        state.position += state.velocity * dt_seconds;

        const math::AABB& box = bounds.world_bounds;
        if (!box.valid()) {
            return;
        }
        if (state.position.x < box.min.x) {
            state.position.x = box.min.x;
            state.velocity.x = std::fabs(state.velocity.x);
        } else if (state.position.x > box.max.x) {
            state.position.x = box.max.x;
            state.velocity.x = -std::fabs(state.velocity.x);
        }
        if (state.position.z < box.min.z) {
            state.position.z = box.min.z;
            state.velocity.z = std::fabs(state.velocity.z);
        } else if (state.position.z > box.max.z) {
            state.position.z = box.max.z;
            state.velocity.z = -std::fabs(state.velocity.z);
        }
        if (state.position.y > box.max.y) {
            state.position.y = box.max.y;
            state.velocity.y = -std::fabs(state.velocity.y) * 0.5f;
        }
        if (state.position.y <= box.min.y) {
            state.position.y = box.min.y;
            launch(state, params, bounds);
        }
    }

private:
    void launch(TargetKinematics& state, const MovementParams& params,
                const MovementBounds& bounds) {
        const math::AABB& box = bounds.world_bounds;
        float speed_lo = 0.0f, speed_hi = 0.0f;
        effective_speed_range(params, speed_lo, speed_hi);
        const float horiz = rng_.uniform(speed_lo, speed_hi);
        const float angle = rng_.uniform(0.0f, math::kTwoPi);
        state.velocity.x = std::cos(angle) * horiz;
        state.velocity.z = std::sin(angle) * horiz * 0.35f;

        const float height = box.valid() ? std::max(box.max.y - box.min.y, 1.5f) : 3.5f;
        const float apex =
            params.amplitude > math::kEpsilon
                ? std::clamp(params.amplitude * rng_.uniform(0.72f, 1.0f), 0.5f, height * 0.92f)
                : height * rng_.uniform(0.55f, 0.92f);
        const float gravity = std::max(params.gravity, 2.0f);
        state.velocity.y = std::sqrt(2.0f * gravity * apex);
        if (box.valid()) {
            const float lift = std::min(0.05f, std::max(0.0f, (box.max.y - box.min.y) * 0.25f));
            state.position.y = box.min.y + lift;
            clamp_position(state.position, box);
        }
    }

    Rng rng_;
};

// Smooth 3D figure-8 / Lissajous aerial glide for precision vertical + horizontal tracking.
class SpiralGlideMovement final : public IMovementBehavior {
public:
    std::string_view type_name() const noexcept override { return "spiral_glide"; }

    void reset(TargetKinematics& state, const MovementParams& params, const MovementBounds& bounds,
               std::uint64_t rng_seed) override {
        rng_.seed(rng_seed);
        phase_x_ = rng_.uniform(0.0f, math::kTwoPi);
        phase_y_ = rng_.uniform(0.0f, math::kTwoPi);
        center_ = bounds.world_bounds.valid() ? bounds.world_bounds.center() : state.position;
        amp_x_ =
            params.amplitude > math::kEpsilon
                ? params.amplitude
                : (bounds.world_bounds.valid() ? bounds.world_bounds.extents().x * 0.85f : 3.5f);
        amp_y_ =
            params.vertical_amplitude > math::kEpsilon
                ? params.vertical_amplitude
                : (bounds.world_bounds.valid() ? bounds.world_bounds.extents().y * 0.80f : 1.5f);
        freq_ = std::max(0.08f, params.frequency_hz > math::kEpsilon ? params.frequency_hz : 0.28f);
        state.age_seconds = 0.0f;
        state.position = sample(0.0f, bounds.world_bounds);
        state.velocity = {};
    }

    void update(TargetKinematics& state, float dt_seconds, const MovementParams&,
                const MovementBounds& bounds) override {
        if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
            return;
        }
        state.age_seconds += dt_seconds;
        const math::vec3 prev = state.position;
        const math::vec3 next = sample(state.age_seconds, bounds.world_bounds);
        state.position = next;
        if (dt_seconds > math::kEpsilon) {
            state.velocity = (next - prev) / dt_seconds;
        }
    }

private:
    math::vec3 sample(float t, const math::AABB& box) const {
        const float w = math::kTwoPi * freq_;
        math::vec3 p{
            center_.x + amp_x_ * std::sin(w * t + phase_x_),
            center_.y + amp_y_ * std::sin(1.5f * w * t + phase_y_),
            center_.z + std::min(amp_x_ * 0.18f, 0.8f) * std::cos(0.75f * w * t + phase_x_),
        };
        clamp_position(p, box);
        return p;
    }

    Rng rng_;
    math::vec3 center_{0.0f, 2.4f, -4.5f};
    float phase_x_ = 0.0f;
    float phase_y_ = 0.0f;
    float amp_x_ = 3.5f;
    float amp_y_ = 1.4f;
    float freq_ = 0.28f;
};

class MovementRegistry final : public IMovementRegistry {
public:
    Status register_behavior(std::string type_name, FactoryFn factory) override {
        if (type_name.empty()) {
            return Status::error(ErrorCode::InvalidArgument,
                                 "movement behavior type name must not be empty");
        }
        if (!factory) {
            return Status::error(ErrorCode::InvalidArgument,
                                 "movement behavior factory for '" + type_name + "' is empty");
        }
        std::lock_guard<std::mutex> lock(mutex_);
        if (factories_.find(type_name) != factories_.end()) {
            return Status::error(ErrorCode::InvalidArgument,
                                 "movement behavior '" + type_name + "' is already registered");
        }
        factories_.emplace(std::move(type_name), std::move(factory));
        return Status::ok_status();
    }

    Result<std::unique_ptr<IMovementBehavior>> create(std::string_view type_name) const override {
        FactoryFn factory;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto it = factories_.find(std::string(type_name));
            if (it == factories_.end()) {
                return Result<std::unique_ptr<IMovementBehavior>>(ErrorCode::NotFound,
                                                                  "unknown movement behavior '" +
                                                                      std::string(type_name) + "'");
            }
            factory = it->second;
        }
        std::unique_ptr<IMovementBehavior> instance = factory();
        if (!instance) {
            return Result<std::unique_ptr<IMovementBehavior>>(
                ErrorCode::InternalError,
                "movement behavior factory for '" + std::string(type_name) + "' returned null");
        }
        return Result<std::unique_ptr<IMovementBehavior>>(std::move(instance));
    }

    bool has(std::string_view type_name) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return factories_.find(std::string(type_name)) != factories_.end();
    }

    std::vector<std::string> registered_types() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string> names;
        names.reserve(factories_.size());
        for (const auto& entry : factories_) {
            names.push_back(entry.first);
        }
        std::sort(names.begin(), names.end());
        return names;
    }

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::string, FactoryFn> factories_;
};

} // namespace

std::unique_ptr<IMovementRegistry> create_default_movement_registry() {
    auto registry = std::make_unique<MovementRegistry>();
    (void)registry->register_behavior("static", [] { return std::make_unique<StaticMovement>(); });
    (void)registry->register_behavior("strafe", [] { return std::make_unique<StrafeMovement>(); });
    (void)registry->register_behavior("bounce", [] { return std::make_unique<BounceMovement>(); });
    (void)registry->register_behavior("sine_orbit",
                                      [] { return std::make_unique<SineOrbitMovement>(); });
    (void)registry->register_behavior("crouch_strafe",
                                      [] { return std::make_unique<CrouchStrafeMovement>(); });
    (void)registry->register_behavior("jiggle_peek",
                                      [] { return std::make_unique<JigglePeekMovement>(); });
    (void)registry->register_behavior("popcorn",
                                      [] { return std::make_unique<PopcornMovement>(); });
    (void)registry->register_behavior("spiral_glide",
                                      [] { return std::make_unique<SpiralGlideMovement>(); });
    return registry;
}

} // namespace aim
