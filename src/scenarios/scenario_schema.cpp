#include "scenario_schema.hpp"

#include <cmath>
#include <utility>

namespace aim::scenarios {
namespace {

constexpr std::int64_t kMaxU32 =
    static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max());

void validate_movement(const Json& movement, std::string_view path, SchemaChecker& checker) {
    if (!checker.expect_object(movement, path)) {
        return;
    }
    checker.allowed_keys(movement, path,
                         {"type", "speed_min", "speed_max", "acceleration",
                          "direction_change_min_s", "direction_change_max_s", "amplitude",
                          "frequency_hz", "gravity", "restitution", "orbit_radius",
                          "vertical_amplitude", "extra_params"});
    if (!checker.ok()) {
        return;
    }
    checker.string_field(movement, "type", path, true, false);
    const Json* speed_min =
        checker.number_field(movement, "speed_min", path, false, SchemaChecker::at_least(0.0));
    const Json* speed_max =
        checker.number_field(movement, "speed_max", path, false, SchemaChecker::at_least(0.0));
    if (checker.ok() && speed_min != nullptr && speed_max != nullptr &&
        speed_min->get<double>() > speed_max->get<double>()) {
        checker.fail(join_path(path, "speed_min") + " must be <= speed_max");
        return;
    }
    checker.number_field(movement, "acceleration", path, false, SchemaChecker::at_least(0.0));
    const Json* dir_min = checker.number_field(movement, "direction_change_min_s", path, false,
                                               SchemaChecker::at_least(0.0));
    const Json* dir_max = checker.number_field(movement, "direction_change_max_s", path, false,
                                               SchemaChecker::at_least(0.0));
    if (checker.ok() && dir_min != nullptr && dir_max != nullptr &&
        dir_min->get<double>() > dir_max->get<double>()) {
        checker.fail(join_path(path, "direction_change_min_s") +
                     " must be <= direction_change_max_s");
        return;
    }
    checker.number_field(movement, "amplitude", path, false, SchemaChecker::at_least(0.0));
    checker.number_field(movement, "frequency_hz", path, false, SchemaChecker::at_least(0.0));
    checker.number_field(movement, "gravity", path, false, SchemaChecker::at_least(0.0));
    checker.number_field(movement, "restitution", path, false, SchemaChecker::between(0.0, 1.5));
    checker.number_field(movement, "orbit_radius", path, false, SchemaChecker::at_least(0.0));
    checker.number_field(movement, "vertical_amplitude", path, false, SchemaChecker::at_least(0.0));
    checker.number_map_field(movement, "extra_params", path);
}

void validate_target(const Json& target, std::size_t index, SchemaChecker& checker) {
    const std::string path = "targets[" + std::to_string(index) + "]";
    if (!checker.expect_object(target, path)) {
        return;
    }
    checker.allowed_keys(target, path,
                         {"id", "shape", "radius", "half_height", "headshot_only", "mesh_asset",
                          "max_hp", "hp_regen_per_sec", "regen_delay_s", "color", "spawn_weight",
                          "movement"});
    if (!checker.ok()) {
        return;
    }
    checker.string_field(target, "id", path, true, false);
    checker.enum_field(target, "shape", path, false, {"sphere", "capsule", "mesh"});
    checker.number_field(target, "radius", path, false, SchemaChecker::above(0.0));
    checker.number_field(target, "half_height", path, false, SchemaChecker::at_least(0.0));
    checker.bool_field(target, "headshot_only", path, false);
    checker.string_field(target, "mesh_asset", path, false);
    checker.number_field(target, "max_hp", path, false, SchemaChecker::above(0.0));
    checker.number_field(target, "hp_regen_per_sec", path, false, SchemaChecker::at_least(0.0));
    checker.number_field(target, "regen_delay_s", path, false, SchemaChecker::at_least(0.0));
    if (const Json* color = checker.vec_field(target, "color", path, 4, false)) {
        for (std::size_t c = 0; c < 4; ++c) {
            const double comp = (*color)[c].get<double>();
            if (comp < 0.0 || comp > 1.0) {
                checker.fail(join_path(path, "color") + "[" + std::to_string(c) +
                             "] must be in [0, 1]");
                return;
            }
        }
    }
    checker.number_field(target, "spawn_weight", path, false, SchemaChecker::above(0.0));
    if (!checker.ok()) {
        return;
    }
    if (const Json* movement = checker.require(target, "movement", path)) {
        validate_movement(*movement, path + ".movement", checker);
    }
}

void validate_arena(const Json& arena, SchemaChecker& checker) {
    if (!checker.expect_object(arena, "arena")) {
        return;
    }
    checker.allowed_keys(arena, "arena",
                         {"model_asset", "room_half_extents", "player_spawn",
                          "player_initial_yaw_deg", "player_initial_pitch_deg",
                          "allow_player_movement"});
    if (!checker.ok()) {
        return;
    }
    checker.string_field(arena, "model_asset", "arena", false);
    if (const Json* ext = checker.vec_field(arena, "room_half_extents", "arena", 3, false)) {
        for (std::size_t c = 0; c < 3; ++c) {
            if ((*ext)[c].get<double>() <= 0.0) {
                checker.fail("arena.room_half_extents[" + std::to_string(c) + "] must be > 0");
                return;
            }
        }
    }
    checker.vec_field(arena, "player_spawn", "arena", 3, false);
    checker.number_field(arena, "player_initial_yaw_deg", "arena", false);
    checker.number_field(arena, "player_initial_pitch_deg", "arena", false);
    checker.bool_field(arena, "allow_player_movement", "arena", false);
}

void validate_weapon(const Json& weapon, SchemaChecker& checker) {
    if (!checker.expect_object(weapon, "weapon")) {
        return;
    }
    checker.allowed_keys(weapon, "weapon",
                         {"automatic", "fire_rate_hz", "damage_per_hit", "continuous_beam",
                          "spread_rad", "magazine_size", "reload_time_s"});
    if (!checker.ok()) {
        return;
    }
    checker.bool_field(weapon, "automatic", "weapon", false);
    checker.number_field(weapon, "fire_rate_hz", "weapon", false, SchemaChecker::above(0.0));
    checker.number_field(weapon, "damage_per_hit", "weapon", false, SchemaChecker::above(0.0));
    checker.bool_field(weapon, "continuous_beam", "weapon", false);
    checker.number_field(weapon, "spread_rad", "weapon", false, SchemaChecker::at_least(0.0));
    checker.integer_field(weapon, "magazine_size", "weapon", false, 0, kMaxU32);
    checker.number_field(weapon, "reload_time_s", "weapon", false, SchemaChecker::at_least(0.0));
}

void validate_spawn(const Json& spawn, SchemaChecker& checker) {
    if (!checker.expect_object(spawn, "spawn")) {
        return;
    }
    checker.allowed_keys(spawn, "spawn",
                         {"pattern", "volume_min", "volume_max", "grid_cols", "grid_rows",
                          "grid_spacing", "min_target_separation", "simultaneous_targets",
                          "respawn_delay_s", "fixed_points"});
    if (!checker.ok()) {
        return;
    }
    const Json* pattern = checker.enum_field(spawn, "pattern", "spawn", false,
                                             {"random_volume", "grid", "arc", "fixed_points"});
    const Json* vol_min = checker.vec_field(spawn, "volume_min", "spawn", 3, false);
    const Json* vol_max = checker.vec_field(spawn, "volume_max", "spawn", 3, false);
    if (checker.ok() && vol_min != nullptr && vol_max != nullptr) {
        for (std::size_t c = 0; c < 3; ++c) {
            if ((*vol_min)[c].get<double>() > (*vol_max)[c].get<double>()) {
                checker.fail("spawn.volume_min[" + std::to_string(c) + "] must be <= volume_max");
                return;
            }
        }
    }
    checker.integer_field(spawn, "grid_cols", "spawn", false, 1, kMaxU32);
    checker.integer_field(spawn, "grid_rows", "spawn", false, 1, kMaxU32);
    checker.number_field(spawn, "grid_spacing", "spawn", false, SchemaChecker::above(0.0));
    checker.number_field(spawn, "min_target_separation", "spawn", false,
                         SchemaChecker::at_least(0.0));
    checker.integer_field(spawn, "simultaneous_targets", "spawn", false, 1, kMaxU32);
    checker.number_field(spawn, "respawn_delay_s", "spawn", false, SchemaChecker::at_least(0.0));
    const Json* fixed_pts = checker.vec_array_field(spawn, "fixed_points", "spawn", 3);
    if (checker.ok() && pattern != nullptr && pattern->get<std::string>() == "fixed_points" &&
        (fixed_pts == nullptr || fixed_pts->empty())) {
        checker.fail("spawn.fixed_points must be non-empty when pattern is 'fixed_points'");
        return;
    }
}

void validate_scoring(const Json& scoring, SchemaChecker& checker) {
    if (!checker.expect_object(scoring, "scoring")) {
        return;
    }
    checker.allowed_keys(scoring, "scoring",
                         {"points_per_hit", "points_per_kill", "points_per_miss",
                          "points_per_second_on_target", "multiply_by_accuracy"});
    if (!checker.ok()) {
        return;
    }
    checker.number_field(scoring, "points_per_hit", "scoring", false);
    checker.number_field(scoring, "points_per_kill", "scoring", false);
    checker.number_field(scoring, "points_per_miss", "scoring", false);
    checker.number_field(scoring, "points_per_second_on_target", "scoring", false);
    checker.bool_field(scoring, "multiply_by_accuracy", "scoring", false);
}

} // namespace

bool is_valid_id(std::string_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    for (char ch : text) {
        const bool lower = ch >= 'a' && ch <= 'z';
        const bool digit = ch >= '0' && ch <= '9';
        if (!lower && !digit && ch != '_' && ch != '-') {
            return false;
        }
    }
    return true;
}

std::string join_path(std::string_view base, std::string_view key) {
    if (base.empty()) {
        return std::string(key);
    }
    return std::string(base) + "." + std::string(key);
}

SchemaChecker::SchemaChecker(std::string label) : label_(std::move(label)) {}

NumberRule SchemaChecker::at_least(double min) {
    NumberRule rule;
    rule.has_min = true;
    rule.min = min;
    return rule;
}

NumberRule SchemaChecker::above(double min) {
    NumberRule rule;
    rule.has_min = true;
    rule.min = min;
    rule.exclusive_min = true;
    return rule;
}

NumberRule SchemaChecker::between(double min, double max) {
    NumberRule rule;
    rule.has_min = true;
    rule.min = min;
    rule.has_max = true;
    rule.max = max;
    return rule;
}

void SchemaChecker::fail(std::string message) {
    if (!error_.empty()) {
        return;
    }
    error_ = label_.empty() ? std::move(message) : (label_ + ": " + std::move(message));
}

const Json* SchemaChecker::optional(const Json& object, std::string_view key) const {
    if (!object.is_object()) {
        return nullptr;
    }
    const auto it = object.find(std::string(key));
    return it == object.end() ? nullptr : &(*it);
}

const Json* SchemaChecker::require(const Json& object, std::string_view key,
                                   std::string_view path) {
    const Json* value = optional(object, key);
    if (!value) {
        fail(join_path(path, key) + " is required");
    }
    return value;
}

bool SchemaChecker::expect_object(const Json& value, std::string_view path) {
    if (value.is_object()) {
        return true;
    }
    fail((path.empty() ? std::string("root") : std::string(path)) + " must be an object");
    return false;
}

void SchemaChecker::allowed_keys(const Json& object, std::string_view path,
                                 std::initializer_list<std::string_view> allowed) {
    if (!object.is_object()) {
        return;
    }
    for (const auto& entry : object.items()) {
        const std::string& key = entry.key();
        bool known = false;
        for (std::string_view candidate : allowed) {
            if (candidate == key) {
                known = true;
                break;
            }
        }
        if (!known) {
            fail(join_path(path, key) + " is not a recognized field");
            return;
        }
    }
}

const Json* SchemaChecker::string_field(const Json& object, std::string_view key,
                                        std::string_view path, bool required, bool allow_empty,
                                        bool id_pattern) {
    const Json* value = required ? require(object, key, path) : optional(object, key);
    if (!value) {
        return nullptr;
    }
    const std::string field = join_path(path, key);
    if (!value->is_string()) {
        fail(field + " must be a string");
        return nullptr;
    }
    const std::string& text = value->get_ref<const std::string&>();
    if (!allow_empty && text.empty()) {
        fail(field + " must not be empty");
        return nullptr;
    }
    if (id_pattern && !is_valid_id(text)) {
        fail(field + " must match ^[a-z0-9_\\-]+$");
        return nullptr;
    }
    return value;
}

const Json* SchemaChecker::enum_field(const Json& object, std::string_view key,
                                      std::string_view path, bool required,
                                      std::initializer_list<std::string_view> allowed) {
    const Json* value = required ? require(object, key, path) : optional(object, key);
    if (!value) {
        return nullptr;
    }
    const std::string field = join_path(path, key);
    if (!value->is_string()) {
        fail(field + " must be a string");
        return nullptr;
    }
    const std::string& text = value->get_ref<const std::string&>();
    bool found = false;
    for (std::string_view candidate : allowed) {
        if (candidate == text) {
            found = true;
            break;
        }
    }
    if (!found) {
        fail(field + " has unsupported value '" + text + "'");
        return nullptr;
    }
    return value;
}

const Json* SchemaChecker::number_field(const Json& object, std::string_view key,
                                        std::string_view path, bool required,
                                        const NumberRule& rule) {
    const Json* value = required ? require(object, key, path) : optional(object, key);
    if (!value) {
        return nullptr;
    }
    const std::string field = join_path(path, key);
    if (!value->is_number()) {
        fail(field + " must be a number");
        return nullptr;
    }
    const double number = value->get<double>();
    if (!std::isfinite(number)) {
        fail(field + " must be finite");
        return nullptr;
    }
    if (rule.has_min) {
        const bool invalid = rule.exclusive_min ? (number <= rule.min) : (number < rule.min);
        if (invalid) {
            fail(field + (rule.exclusive_min ? " must be > " : " must be >= ") +
                 std::to_string(rule.min));
            return nullptr;
        }
    }
    if (rule.has_max && number > rule.max) {
        fail(field + " must be <= " + std::to_string(rule.max));
        return nullptr;
    }
    return value;
}

const Json* SchemaChecker::integer_field(const Json& object, std::string_view key,
                                         std::string_view path, bool required,
                                         std::int64_t min_value, std::int64_t max_value) {
    const Json* value = required ? require(object, key, path) : optional(object, key);
    if (!value) {
        return nullptr;
    }
    const std::string field = join_path(path, key);
    if (!value->is_number_integer()) {
        fail(field + " must be an integer");
        return nullptr;
    }
    std::int64_t number = 0;
    if (value->is_number_unsigned()) {
        const std::uint64_t unsigned_value = value->get<std::uint64_t>();
        if (unsigned_value > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            fail(field + " is out of range");
            return nullptr;
        }
        number = static_cast<std::int64_t>(unsigned_value);
    } else {
        number = value->get<std::int64_t>();
    }
    if (number < min_value || number > max_value) {
        fail(field + " has invalid value (expected range " + std::to_string(min_value) + ".." +
             std::to_string(max_value) + ")");
        return nullptr;
    }
    return value;
}

const Json* SchemaChecker::bool_field(const Json& object, std::string_view key,
                                      std::string_view path, bool required) {
    const Json* value = required ? require(object, key, path) : optional(object, key);
    if (!value) {
        return nullptr;
    }
    if (!value->is_boolean()) {
        fail(join_path(path, key) + " must be a boolean");
        return nullptr;
    }
    return value;
}

bool SchemaChecker::vec_value(const Json& value, std::string_view field, std::size_t count) {
    if (!value.is_array()) {
        fail(std::string(field) + " must be an array of " + std::to_string(count) + " numbers");
        return false;
    }
    if (value.size() != count) {
        fail(std::string(field) + " must contain exactly " + std::to_string(count) + " numbers");
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!value[i].is_number()) {
            fail(std::string(field) + "[" + std::to_string(i) + "] must be a number");
            return false;
        }
        if (!std::isfinite(value[i].get<double>())) {
            fail(std::string(field) + "[" + std::to_string(i) + "] must be finite");
            return false;
        }
    }
    return true;
}

const Json* SchemaChecker::vec_field(const Json& object, std::string_view key,
                                     std::string_view path, std::size_t count, bool required) {
    const Json* value = required ? require(object, key, path) : optional(object, key);
    if (!value) {
        return nullptr;
    }
    const std::string field = join_path(path, key);
    if (!vec_value(*value, field, count)) {
        return nullptr;
    }
    return value;
}

const Json* SchemaChecker::string_array_field(const Json& object, std::string_view key,
                                              std::string_view path) {
    const Json* value = optional(object, key);
    if (!value) {
        return nullptr;
    }
    const std::string field = join_path(path, key);
    if (!value->is_array()) {
        fail(field + " must be an array of strings");
        return nullptr;
    }
    for (std::size_t i = 0; i < value->size(); ++i) {
        if (!(*value)[i].is_string()) {
            fail(field + "[" + std::to_string(i) + "] must be a string");
            return nullptr;
        }
    }
    return value;
}

const Json* SchemaChecker::vec_array_field(const Json& object, std::string_view key,
                                           std::string_view path, std::size_t vec_count) {
    const Json* value = optional(object, key);
    if (!value) {
        return nullptr;
    }
    const std::string field = join_path(path, key);
    if (!value->is_array()) {
        fail(field + " must be an array");
        return nullptr;
    }
    for (std::size_t i = 0; i < value->size(); ++i) {
        const std::string element_field = field + "[" + std::to_string(i) + "]";
        if (!vec_value((*value)[i], element_field, vec_count)) {
            return nullptr;
        }
    }
    return value;
}

const Json* SchemaChecker::number_map_field(const Json& object, std::string_view key,
                                            std::string_view path) {
    const Json* value = optional(object, key);
    if (!value) {
        return nullptr;
    }
    const std::string field = join_path(path, key);
    if (!value->is_object()) {
        fail(field + " must be an object of numbers");
        return nullptr;
    }
    for (const auto& entry : value->items()) {
        if (!entry.value().is_number()) {
            fail(field + "." + entry.key() + " must be a number");
            return nullptr;
        }
        if (!std::isfinite(entry.value().get<double>())) {
            fail(field + "." + entry.key() + " must be finite");
            return nullptr;
        }
    }
    return value;
}

void validate_scenario_schema(const Json& root, SchemaChecker& checker) {
    if (!checker.expect_object(root, "")) {
        return;
    }
    checker.allowed_keys(root, "",
                         {"schema_version", "id", "name", "description", "author", "tags", "mode",
                          "duration_seconds", "countdown_seconds", "arena", "weapon", "spawn",
                          "scoring", "targets"});
    if (!checker.ok()) {
        return;
    }
    checker.integer_field(root, "schema_version", "", true, 1, 1);
    checker.string_field(root, "id", "", true, false, true);
    checker.string_field(root, "name", "", true, false, false);
    checker.string_field(root, "description", "", false);
    checker.string_field(root, "author", "", false);
    checker.string_array_field(root, "tags", "");
    checker.enum_field(root, "mode", "", true, {"clicking", "tracking", "switching"});
    checker.number_field(root, "duration_seconds", "", true, SchemaChecker::above(0.0));
    checker.number_field(root, "countdown_seconds", "", false, SchemaChecker::at_least(0.0));
    if (!checker.ok()) {
        return;
    }
    if (const Json* arena = checker.optional(root, "arena")) {
        validate_arena(*arena, checker);
    }
    if (!checker.ok()) {
        return;
    }
    if (const Json* weapon = checker.optional(root, "weapon")) {
        validate_weapon(*weapon, checker);
    }
    if (!checker.ok()) {
        return;
    }
    if (const Json* spawn = checker.optional(root, "spawn")) {
        validate_spawn(*spawn, checker);
    }
    if (!checker.ok()) {
        return;
    }
    if (const Json* scoring = checker.optional(root, "scoring")) {
        validate_scoring(*scoring, checker);
    }
    if (!checker.ok()) {
        return;
    }
    const Json* targets = checker.require(root, "targets", "");
    if (!targets) {
        return;
    }
    if (!targets->is_array()) {
        checker.fail("targets must be an array");
        return;
    }
    if (targets->empty()) {
        checker.fail("targets must not be empty");
        return;
    }
    for (std::size_t i = 0; i < targets->size(); ++i) {
        validate_target((*targets)[i], i, checker);
        if (!checker.ok()) {
            return;
        }
    }
}

void validate_playlist_schema(const Json& root, SchemaChecker& checker) {
    if (!checker.expect_object(root, "")) {
        return;
    }
    checker.allowed_keys(root, "", {"schema_version", "id", "name", "description", "entries"});
    if (!checker.ok()) {
        return;
    }
    checker.integer_field(root, "schema_version", "", true, 1, 1);
    checker.string_field(root, "id", "", true, false, true);
    checker.string_field(root, "name", "", true, false, false);
    checker.string_field(root, "description", "", false);
    if (!checker.ok()) {
        return;
    }
    const Json* entries = checker.require(root, "entries", "");
    if (!entries) {
        return;
    }
    if (!entries->is_array()) {
        checker.fail("entries must be an array");
        return;
    }
    if (entries->empty()) {
        checker.fail("entries must not be empty");
        return;
    }
    for (std::size_t i = 0; i < entries->size(); ++i) {
        const std::string path = "entries[" + std::to_string(i) + "]";
        const Json& entry = (*entries)[i];
        if (!checker.expect_object(entry, path)) {
            return;
        }
        checker.allowed_keys(entry, path, {"scenario_id", "play_count"});
        if (!checker.ok()) {
            return;
        }
        checker.string_field(entry, "scenario_id", path, true, false);
        checker.integer_field(entry, "play_count", path, false, 1, kMaxU32);
        if (!checker.ok()) {
            return;
        }
    }
}

} // namespace aim::scenarios
