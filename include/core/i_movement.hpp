#pragma once

#include "core/result.hpp"
#include "core/types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aim {

struct MovementBounds {
    math::AABB world_bounds =
        math::AABB::from_center_extents({0.0f, 2.5f, 0.0f}, {8.0f, 2.5f, 4.0f});
    math::vec3 player_position{0.0f, 1.7f, 8.0f};
};

struct MovementParams {
    std::string type = "static";
    float speed_min = 0.0f;
    float speed_max = 0.0f;
    float acceleration = 25.0f;
    float direction_change_min_s = 0.4f;
    float direction_change_max_s = 1.4f;
    float amplitude = 2.0f;
    float frequency_hz = 0.5f;
    float gravity = 9.81f;
    float restitution = 1.0f;
    float orbit_radius = 8.0f;
    float vertical_amplitude = 0.5f;
    std::unordered_map<std::string, float> extra_params;
};

struct TargetKinematics {
    math::vec3 position{0.0f, 2.0f, 0.0f};
    math::vec3 velocity{0.0f, 0.0f, 0.0f};
    math::quat rotation = math::quat::identity();
    float age_seconds = 0.0f;
};

// Extensible target motion contract so custom drills can plug in new patterns
// without modifying core simulation code.
class IMovementBehavior : public NonCopyable {
public:
    virtual ~IMovementBehavior() = default;

    [[nodiscard]] virtual std::string_view type_name() const noexcept = 0;
    virtual void reset(TargetKinematics& state, const MovementParams& params,
                       const MovementBounds& bounds, std::uint64_t rng_seed) = 0;
    virtual void update(TargetKinematics& state, float dt_seconds, const MovementParams& params,
                        const MovementBounds& bounds) = 0;
};

class IMovementRegistry : public NonCopyable {
public:
    using FactoryFn = std::function<std::unique_ptr<IMovementBehavior>()>;

    virtual ~IMovementRegistry() = default;

    virtual Status register_behavior(std::string type_name, FactoryFn factory) = 0;
    [[nodiscard]] virtual Result<std::unique_ptr<IMovementBehavior>>
    create(std::string_view type_name) const = 0;
    [[nodiscard]] virtual bool has(std::string_view type_name) const = 0;
    [[nodiscard]] virtual std::vector<std::string> registered_types() const = 0;
};

// Built-in behaviors required: "static", "strafe", "bounce", "sine_orbit".
std::unique_ptr<IMovementRegistry> create_default_movement_registry();

} // namespace aim
