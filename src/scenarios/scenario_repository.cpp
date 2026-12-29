#include "core/i_scenario.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace aim {
namespace {

using Json = nlohmann::json;

constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ull;
constexpr std::uint64_t kFnvPrime = 1099511628211ull;

std::uint64_t fnv1a64(std::string_view bytes) noexcept {
    std::uint64_t hash = kFnvOffsetBasis;
    for (char ch : bytes) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(ch));
        hash *= kFnvPrime;
    }
    return hash;
}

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

struct NumberRule {
    bool has_min = false;
    double min = 0.0;
    bool exclusive_min = false;
    bool has_max = false;
    double max = 0.0;
};

class SchemaChecker {
public:
    explicit SchemaChecker(std::string label) : label_(std::move(label)) {}

    [[nodiscard]] bool ok() const noexcept { return error_.empty(); }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }

    static NumberRule at_least(double min) {
        NumberRule rule;
        rule.has_min = true;
        rule.min = min;
        return rule;
    }

    static NumberRule above(double min) {
        NumberRule rule;
        rule.has_min = true;
        rule.min = min;
        rule.exclusive_min = true;
        return rule;
    }

    static NumberRule between(double min, double max) {
        NumberRule rule;
        rule.has_min = true;
        rule.min = min;
        rule.has_max = true;
        rule.max = max;
        return rule;
    }

    void fail(std::string message) {
        if (!error_.empty()) {
            return;
        }
        error_ = label_.empty() ? std::move(message) : (label_ + ": " + std::move(message));
    }

    const Json* optional(const Json& object, std::string_view key) const {
        if (!object.is_object()) {
            return nullptr;
        }
        const auto it = object.find(std::string(key));
        return it == object.end() ? nullptr : &(*it);
    }

    const Json* require(const Json& object, std::string_view key, std::string_view path) {
        const Json* value = optional(object, key);
        if (!value) {
            fail(join_path(path, key) + " is required");
        }
        return value;
    }

    bool expect_object(const Json& value, std::string_view path) {
        if (value.is_object()) {
            return true;
        }
        fail((path.empty() ? std::string("root") : std::string(path)) + " must be an object");
        return false;
    }

    void allowed_keys(const Json& object, std::string_view path,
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

    const Json* string_field(const Json& object, std::string_view key, std::string_view path,
                             bool required, bool allow_empty = true, bool id_pattern = false) {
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

    const Json* enum_field(const Json& object, std::string_view key, std::string_view path,
                           bool required, std::initializer_list<std::string_view> allowed) {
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

    const Json* number_field(const Json& object, std::string_view key, std::string_view path,
                             bool required, const NumberRule& rule = NumberRule{}) {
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

    const Json* integer_field(const Json& object, std::string_view key, std::string_view path,
                              bool required,
                              std::int64_t min_value = std::numeric_limits<std::int64_t>::min(),
                              std::int64_t max_value = std::numeric_limits<std::int64_t>::max()) {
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
            if (unsigned_value >
                static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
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

    const Json* bool_field(const Json& object, std::string_view key, std::string_view path,
                           bool required) {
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

    bool vec_value(const Json& value, std::string_view field, std::size_t count) {
        if (!value.is_array()) {
            fail(std::string(field) + " must be an array of " + std::to_string(count) + " numbers");
            return false;
        }
        if (value.size() != count) {
            fail(std::string(field) + " must contain exactly " + std::to_string(count) +
                 " numbers");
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

    const Json* vec_field(const Json& object, std::string_view key, std::string_view path,
                          std::size_t count, bool required) {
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

    const Json* string_array_field(const Json& object, std::string_view key,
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

    const Json* vec_array_field(const Json& object, std::string_view key, std::string_view path,
                                std::size_t vec_count) {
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

    const Json* number_map_field(const Json& object, std::string_view key, std::string_view path) {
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

private:
    std::string label_;
    std::string error_;
};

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

const Json* field_object(const Json& object, std::string_view key) {
    const auto it = object.find(std::string(key));
    return (it == object.end() || !it->is_object()) ? nullptr : &(*it);
}

const Json* field_array(const Json& object, std::string_view key, std::size_t size) {
    const auto it = object.find(std::string(key));
    if (it == object.end() || !it->is_array() || it->size() != size) {
        return nullptr;
    }
    return &(*it);
}

float field_float(const Json& object, std::string_view key, float fallback) {
    const auto it = object.find(std::string(key));
    return it == object.end() ? fallback : static_cast<float>(it->get<double>());
}

std::int64_t to_integer(const Json& value) {
    if (value.is_number_unsigned()) {
        return static_cast<std::int64_t>(value.get<std::uint64_t>());
    }
    return value.get<std::int64_t>();
}

std::uint32_t field_u32(const Json& object, std::string_view key, std::uint32_t fallback) {
    const auto it = object.find(std::string(key));
    return it == object.end() ? fallback : static_cast<std::uint32_t>(to_integer(*it));
}

bool field_bool(const Json& object, std::string_view key, bool fallback) {
    const auto it = object.find(std::string(key));
    return it == object.end() ? fallback : it->get<bool>();
}

std::string field_string(const Json& object, std::string_view key, std::string_view fallback) {
    const auto it = object.find(std::string(key));
    return it == object.end() ? std::string(fallback) : it->get<std::string>();
}

math::vec3 parse_vec3(const Json& value) {
    return {
        static_cast<float>(value[0].get<double>()),
        static_cast<float>(value[1].get<double>()),
        static_cast<float>(value[2].get<double>()),
    };
}

math::vec4 parse_vec4(const Json& value) {
    return {
        static_cast<float>(value[0].get<double>()),
        static_cast<float>(value[1].get<double>()),
        static_cast<float>(value[2].get<double>()),
        static_cast<float>(value[3].get<double>()),
    };
}

MovementParams parse_movement(const Json& movement) {
    MovementParams params;
    params.type = movement.at("type").get<std::string>();
    params.speed_min = field_float(movement, "speed_min", params.speed_min);
    params.speed_max = field_float(movement, "speed_max", params.speed_max);
    params.acceleration = field_float(movement, "acceleration", params.acceleration);
    params.direction_change_min_s =
        field_float(movement, "direction_change_min_s", params.direction_change_min_s);
    params.direction_change_max_s =
        field_float(movement, "direction_change_max_s", params.direction_change_max_s);
    params.amplitude = field_float(movement, "amplitude", params.amplitude);
    params.frequency_hz = field_float(movement, "frequency_hz", params.frequency_hz);
    params.gravity = field_float(movement, "gravity", params.gravity);
    params.restitution = field_float(movement, "restitution", params.restitution);
    params.orbit_radius = field_float(movement, "orbit_radius", params.orbit_radius);
    params.vertical_amplitude =
        field_float(movement, "vertical_amplitude", params.vertical_amplitude);
    if (const Json* extra = field_object(movement, "extra_params")) {
        for (const auto& entry : extra->items()) {
            params.extra_params.emplace(entry.key(),
                                        static_cast<float>(entry.value().get<double>()));
        }
    }
    return params;
}

SpawnRule parse_spawn(const Json& root) {
    SpawnRule spawn;
    const Json* object = field_object(root, "spawn");
    if (!object) {
        return spawn;
    }
    spawn.pattern = field_string(*object, "pattern", spawn.pattern);
    math::AABB volume = spawn.volume;
    if (const Json* value = field_array(*object, "volume_min", 3)) {
        volume.min = parse_vec3(*value);
    }
    if (const Json* value = field_array(*object, "volume_max", 3)) {
        volume.max = parse_vec3(*value);
    }
    spawn.volume = volume;
    spawn.grid_cols = field_u32(*object, "grid_cols", spawn.grid_cols);
    spawn.grid_rows = field_u32(*object, "grid_rows", spawn.grid_rows);
    spawn.grid_spacing = field_float(*object, "grid_spacing", spawn.grid_spacing);
    spawn.min_target_separation =
        field_float(*object, "min_target_separation", spawn.min_target_separation);
    spawn.simultaneous_targets =
        field_u32(*object, "simultaneous_targets", spawn.simultaneous_targets);
    spawn.respawn_delay_s = field_float(*object, "respawn_delay_s", spawn.respawn_delay_s);
    const auto fixed_points = object->find("fixed_points");
    if (fixed_points != object->end() && fixed_points->is_array()) {
        spawn.fixed_points.reserve(fixed_points->size());
        for (const Json& point : *fixed_points) {
            spawn.fixed_points.push_back(parse_vec3(point));
        }
    }
    return spawn;
}

ScenarioDefinition parse_scenario_definition(const Json& root, const std::filesystem::path& source,
                                             std::uint64_t hash) {
    ScenarioDefinition def;
    def.source_path = source;
    def.content_hash = hash;
    def.schema_version = static_cast<std::uint32_t>(to_integer(root.at("schema_version")));
    def.id = root.at("id").get<std::string>();
    def.name = root.at("name").get<std::string>();
    def.description = field_string(root, "description", def.description);
    def.author = field_string(root, "author", def.author);
    const auto tags = root.find("tags");
    if (tags != root.end() && tags->is_array()) {
        def.tags.reserve(tags->size());
        for (const Json& tag : *tags) {
            def.tags.push_back(tag.get<std::string>());
        }
    }
    const std::string mode = root.at("mode").get<std::string>();
    if (mode == "clicking") {
        def.mode = ScenarioMode::Clicking;
    } else if (mode == "tracking") {
        def.mode = ScenarioMode::Tracking;
    } else {
        def.mode = ScenarioMode::Switching;
    }
    def.duration_seconds = static_cast<float>(root.at("duration_seconds").get<double>());
    def.countdown_seconds = field_float(root, "countdown_seconds", def.countdown_seconds);

    if (const Json* arena = field_object(root, "arena")) {
        def.arena.model_asset = field_string(*arena, "model_asset", def.arena.model_asset);
        if (const Json* value = field_array(*arena, "room_half_extents", 3)) {
            def.arena.room_half_extents = parse_vec3(*value);
        }
        if (const Json* value = field_array(*arena, "player_spawn", 3)) {
            def.arena.player_spawn = parse_vec3(*value);
        }
        def.arena.player_initial_yaw_deg =
            field_float(*arena, "player_initial_yaw_deg", def.arena.player_initial_yaw_deg);
        def.arena.player_initial_pitch_deg =
            field_float(*arena, "player_initial_pitch_deg", def.arena.player_initial_pitch_deg);
        def.arena.allow_player_movement =
            field_bool(*arena, "allow_player_movement", def.arena.allow_player_movement);
    }

    if (const Json* weapon = field_object(root, "weapon")) {
        def.weapon.automatic = field_bool(*weapon, "automatic", def.weapon.automatic);
        def.weapon.fire_rate_hz = field_float(*weapon, "fire_rate_hz", def.weapon.fire_rate_hz);
        def.weapon.damage_per_hit =
            field_float(*weapon, "damage_per_hit", def.weapon.damage_per_hit);
        def.weapon.continuous_beam =
            field_bool(*weapon, "continuous_beam", def.weapon.continuous_beam);
        def.weapon.spread_rad = field_float(*weapon, "spread_rad", def.weapon.spread_rad);
        def.weapon.magazine_size = field_u32(*weapon, "magazine_size", def.weapon.magazine_size);
        def.weapon.reload_time_s = field_float(*weapon, "reload_time_s", def.weapon.reload_time_s);
    }

    def.spawn = parse_spawn(root);

    if (const Json* scoring = field_object(root, "scoring")) {
        def.scoring.points_per_hit =
            field_float(*scoring, "points_per_hit", def.scoring.points_per_hit);
        def.scoring.points_per_kill =
            field_float(*scoring, "points_per_kill", def.scoring.points_per_kill);
        def.scoring.points_per_miss =
            field_float(*scoring, "points_per_miss", def.scoring.points_per_miss);
        def.scoring.points_per_second_on_target = field_float(
            *scoring, "points_per_second_on_target", def.scoring.points_per_second_on_target);
        def.scoring.multiply_by_accuracy =
            field_bool(*scoring, "multiply_by_accuracy", def.scoring.multiply_by_accuracy);
    }

    for (const Json& target : root.at("targets")) {
        TargetArchetype archetype;
        archetype.id = target.at("id").get<std::string>();
        const std::string shape = field_string(target, "shape", "sphere");
        if (shape == "capsule") {
            archetype.shape = HitShapeType::Capsule;
        } else if (shape == "mesh") {
            archetype.shape = HitShapeType::Mesh;
        } else {
            archetype.shape = HitShapeType::Sphere;
        }
        archetype.radius = field_float(target, "radius", archetype.radius);
        archetype.half_height = field_float(target, "half_height", archetype.half_height);
        archetype.headshot_only = field_bool(target, "headshot_only", archetype.headshot_only);
        archetype.mesh_asset = field_string(target, "mesh_asset", archetype.mesh_asset);
        archetype.max_hp = field_float(target, "max_hp", archetype.max_hp);
        archetype.hp_regen_per_sec =
            field_float(target, "hp_regen_per_sec", archetype.hp_regen_per_sec);
        archetype.regen_delay_s = field_float(target, "regen_delay_s", archetype.regen_delay_s);
        if (const Json* color = field_array(target, "color", 4)) {
            archetype.color = parse_vec4(*color);
        }
        archetype.spawn_weight = field_float(target, "spawn_weight", archetype.spawn_weight);
        archetype.movement = parse_movement(target.at("movement"));
        def.targets.push_back(std::move(archetype));
    }
    return def;
}

PlaylistDefinition parse_playlist_definition(const Json& root, const std::filesystem::path& source,
                                             std::uint64_t hash) {
    PlaylistDefinition def;
    def.source_path = source;
    def.content_hash = hash;
    def.schema_version = static_cast<std::uint32_t>(to_integer(root.at("schema_version")));
    def.id = root.at("id").get<std::string>();
    def.name = root.at("name").get<std::string>();
    def.description = field_string(root, "description", def.description);
    for (const Json& entry : root.at("entries")) {
        PlaylistEntry item;
        item.scenario_id = entry.at("scenario_id").get<std::string>();
        item.play_count = field_u32(entry, "play_count", item.play_count);
        def.entries.push_back(std::move(item));
    }
    return def;
}

Result<ScenarioDefinition> parse_scenario_content(const std::filesystem::path& path,
                                                  std::string_view bytes, std::uint64_t hash) {
    const std::string label = path.string();
    Json root;
    try {
        root = Json::parse(bytes.begin(), bytes.end());
    } catch (const std::exception& error) {
        return Result<ScenarioDefinition>(ErrorCode::ParseError,
                                          label + ": invalid JSON: " + error.what());
    }
    SchemaChecker checker(label);
    validate_scenario_schema(root, checker);
    if (!checker.ok()) {
        return Result<ScenarioDefinition>(ErrorCode::ValidationFailed, checker.error());
    }
    try {
        return Result<ScenarioDefinition>(parse_scenario_definition(root, path, hash));
    } catch (const std::exception& error) {
        return Result<ScenarioDefinition>(
            ErrorCode::ValidationFailed, label + ": failed to interpret scenario: " + error.what());
    }
}

Result<PlaylistDefinition> parse_playlist_content(const std::filesystem::path& path,
                                                  std::string_view bytes, std::uint64_t hash) {
    const std::string label = path.string();
    Json root;
    try {
        root = Json::parse(bytes.begin(), bytes.end());
    } catch (const std::exception& error) {
        return Result<PlaylistDefinition>(ErrorCode::ParseError,
                                          label + ": invalid JSON: " + error.what());
    }
    SchemaChecker checker(label);
    validate_playlist_schema(root, checker);
    if (!checker.ok()) {
        return Result<PlaylistDefinition>(ErrorCode::ValidationFailed, checker.error());
    }
    try {
        return Result<PlaylistDefinition>(parse_playlist_definition(root, path, hash));
    } catch (const std::exception& error) {
        return Result<PlaylistDefinition>(
            ErrorCode::ValidationFailed, label + ": failed to interpret playlist: " + error.what());
    }
}

Status read_file_bytes(const std::filesystem::path& path, std::string& out) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec) {
        return Status::error(ErrorCode::IoError,
                             "cannot inspect '" + path.string() + "': " + ec.message());
    }
    if (!exists) {
        return Status::error(ErrorCode::NotFound, "'" + path.string() + "' does not exist");
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return Status::error(ErrorCode::IoError, "cannot open '" + path.string() + "'");
    }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size < 0) {
        return Status::error(ErrorCode::IoError,
                             "cannot determine size of '" + path.string() + "'");
    }
    file.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    if (size > 0 && !file.read(out.data(), static_cast<std::streamsize>(size))) {
        return Status::error(ErrorCode::IoError, "failed to read '" + path.string() + "'");
    }
    return Status::ok_status();
}

Status list_json_files(const std::filesystem::path& dir, std::vector<std::string>& out_names) {
    out_names.clear();
    std::error_code ec;
    const bool exists = std::filesystem::exists(dir, ec);
    if (ec) {
        return Status::error(ErrorCode::IoError,
                             "cannot inspect '" + dir.string() + "': " + ec.message());
    }
    if (!exists) {
        return Status::error(ErrorCode::NotFound, "directory '" + dir.string() + "' not found");
    }
    const bool is_dir = std::filesystem::is_directory(dir, ec);
    if (ec || !is_dir) {
        return Status::error(ErrorCode::NotFound, "'" + dir.string() + "' is not a directory");
    }
    std::filesystem::directory_iterator iterator(
        dir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) {
        return Status::error(ErrorCode::IoError,
                             "cannot enumerate '" + dir.string() + "': " + ec.message());
    }
    const std::filesystem::directory_iterator end;
    while (iterator != end) {
        const std::filesystem::directory_entry& entry = *iterator;
        std::error_code entry_ec;
        if (entry.is_regular_file(entry_ec) && !entry_ec &&
            entry.path().extension().string() == ".json") {
            out_names.push_back(entry.path().filename().string());
        }
        iterator.increment(ec);
        if (ec) {
            return Status::error(ErrorCode::IoError,
                                 "cannot enumerate '" + dir.string() + "': " + ec.message());
        }
    }
    std::sort(out_names.begin(), out_names.end());
    return Status::ok_status();
}

struct FileRecord {
    std::filesystem::file_time_type last_write{};
    std::uintmax_t file_size = 0;
    std::uint64_t content_hash = 0;
    std::string id;
    std::string pending_duplicate_id;
    bool valid = false;
};

template <typename Definition, typename ParseFn>
void load_directory_all(const std::filesystem::path& dir,
                        std::map<std::string, Definition>& definitions,
                        std::map<std::string, FileRecord>& records, std::vector<Error>& errors,
                        ParseFn&& parse_fn, std::string_view kind) {
    definitions.clear();
    records.clear();
    std::vector<std::string> names;
    const Status scan = list_json_files(dir, names);
    if (!scan.ok()) {
        errors.push_back(Error{scan.code(), scan.message()});
        return;
    }
    for (const std::string& name : names) {
        const std::filesystem::path path = dir / name;
        std::string bytes;
        Status read = read_file_bytes(path, bytes);
        if (!read.ok()) {
            errors.push_back(Error{read.code(), read.message()});
            continue;
        }
        const std::uint64_t hash = fnv1a64(bytes);
        auto parsed = parse_fn(path, bytes, hash);
        FileRecord record;
        record.content_hash = hash;
        std::error_code ec;
        const auto write_time = std::filesystem::last_write_time(path, ec);
        if (!ec) {
            record.last_write = write_time;
        }
        ec.clear();
        const auto size = std::filesystem::file_size(path, ec);
        if (!ec) {
            record.file_size = size;
        }
        if (!parsed.ok()) {
            errors.push_back(Error{parsed.error().code, parsed.error().message});
            records.emplace(name, std::move(record));
            continue;
        }
        Definition definition = std::move(parsed.value());
        if (definitions.find(definition.id) != definitions.end()) {
            errors.push_back(Error{ErrorCode::ValidationFailed, path.string() + ": duplicate " +
                                                                    std::string(kind) + " id '" +
                                                                    definition.id + "'"});
            record.pending_duplicate_id = definition.id;
            records.emplace(name, std::move(record));
            continue;
        }
        record.id = definition.id;
        record.pending_duplicate_id.clear();
        record.valid = true;
        definitions.emplace(definition.id, std::move(definition));
        records.emplace(name, std::move(record));
    }
}

template <typename Definition, typename ParseFn>
void poll_directory(const std::filesystem::path& dir,
                    std::map<std::string, Definition>& definitions,
                    std::map<std::string, FileRecord>& records,
                    std::vector<std::string>& modified_ids, std::vector<std::string>& errors,
                    ParseFn&& parse_fn, std::string_view kind) {
    std::vector<std::string> names;
    const Status scan = list_json_files(dir, names);
    if (!scan.ok()) {
        errors.push_back(scan.message());
        return;
    }
    const std::set<std::string> seen(names.begin(), names.end());
    std::set<std::string> freed_ids;
    for (auto it = records.begin(); it != records.end();) {
        if (seen.find(it->first) == seen.end()) {
            if (it->second.valid) {
                definitions.erase(it->second.id);
                freed_ids.insert(it->second.id);
                modified_ids.push_back(it->second.id);
            }
            it = records.erase(it);
        } else {
            ++it;
        }
    }

    for (const std::string& name : names) {
        const std::filesystem::path path = dir / name;
        std::string bytes;
        Status read = read_file_bytes(path, bytes);
        if (!read.ok()) {
            errors.push_back(read.message());
            continue;
        }
        const std::uint64_t hash = fnv1a64(bytes);
        const auto record_it = records.find(name);
        const bool retry_duplicate =
            record_it != records.end() && !record_it->second.pending_duplicate_id.empty() &&
            definitions.find(record_it->second.pending_duplicate_id) == definitions.end();
        if (record_it != records.end() && record_it->second.content_hash == hash &&
            !retry_duplicate) {
            continue;
        }
        auto parsed = parse_fn(path, bytes, hash);
        FileRecord next = record_it != records.end() ? record_it->second : FileRecord{};
        next.content_hash = hash;
        std::error_code ec;
        const auto write_time = std::filesystem::last_write_time(path, ec);
        if (!ec) {
            next.last_write = write_time;
        }
        ec.clear();
        const auto size = std::filesystem::file_size(path, ec);
        if (!ec) {
            next.file_size = size;
        }
        if (!parsed.ok()) {
            errors.push_back(parsed.error().message);
            next.pending_duplicate_id.clear();
            records[name] = std::move(next);
            continue;
        }
        Definition definition = std::move(parsed.value());
        const std::string new_id = definition.id;
        const bool same_file_update =
            record_it != records.end() && record_it->second.valid && record_it->second.id == new_id;
        if (definitions.find(new_id) != definitions.end() && !same_file_update) {
            errors.push_back(path.string() + ": duplicate " + std::string(kind) + " id '" + new_id +
                             "'");
            next.pending_duplicate_id = new_id;
            records[name] = std::move(next);
            continue;
        }
        if (record_it != records.end() && record_it->second.valid &&
            record_it->second.id != new_id) {
            definitions.erase(record_it->second.id);
            freed_ids.insert(record_it->second.id);
            modified_ids.push_back(record_it->second.id);
        }
        next.id = new_id;
        next.pending_duplicate_id.clear();
        next.valid = true;
        definitions[new_id] = std::move(definition);
        records[name] = std::move(next);
        modified_ids.push_back(new_id);
    }

    // If an ID was freed mid-loop (e.g. a file changed its ID), promote any waiting duplicate file.
    if (!freed_ids.empty()) {
        for (const std::string& name : names) {
            const auto record_it = records.find(name);
            if (record_it == records.end() || record_it->second.pending_duplicate_id.empty()) {
                continue;
            }
            if (definitions.find(record_it->second.pending_duplicate_id) != definitions.end()) {
                continue;
            }
            const std::filesystem::path path = dir / name;
            std::string bytes;
            if (!read_file_bytes(path, bytes).ok()) {
                continue;
            }
            const std::uint64_t hash = fnv1a64(bytes);
            auto parsed = parse_fn(path, bytes, hash);
            if (!parsed.ok()) {
                continue;
            }
            Definition definition = std::move(parsed.value());
            const std::string new_id = definition.id;
            if (definitions.find(new_id) != definitions.end()) {
                continue;
            }
            if (record_it->second.valid && record_it->second.id != new_id) {
                definitions.erase(record_it->second.id);
                modified_ids.push_back(record_it->second.id);
            }
            record_it->second.content_hash = hash;
            record_it->second.id = new_id;
            record_it->second.pending_duplicate_id.clear();
            record_it->second.valid = true;
            definitions[new_id] = std::move(definition);
            modified_ids.push_back(new_id);
        }
    }
}

Status combine_errors(const std::vector<Error>& errors) {
    if (errors.empty()) {
        return Status::ok_status();
    }
    std::string message;
    for (const Error& error : errors) {
        if (!message.empty()) {
            message += '\n';
        }
        message += error.message;
    }
    return Status::error(errors.front().code, std::move(message));
}

class ScenarioRepository final : public IScenarioRepository {
public:
    Status initialize(const std::filesystem::path& scenarios_dir,
                      const std::filesystem::path& playlists_dir) override {
        scenarios_dir_ = scenarios_dir;
        playlists_dir_ = playlists_dir;
        std::vector<Error> errors;
        load_directory_all(scenarios_dir_, scenarios_, scenario_files_, errors,
                           parse_scenario_content, "scenario");
        load_directory_all(playlists_dir_, playlists_, playlist_files_, errors,
                           parse_playlist_content, "playlist");
        return combine_errors(errors);
    }

    Status reload_all() override {
        std::vector<Error> errors;
        load_directory_all(scenarios_dir_, scenarios_, scenario_files_, errors,
                           parse_scenario_content, "scenario");
        load_directory_all(playlists_dir_, playlists_, playlist_files_, errors,
                           parse_playlist_content, "playlist");
        return combine_errors(errors);
    }

    HotReloadEvent poll_hot_reload() override {
        HotReloadEvent event;
        poll_directory(scenarios_dir_, scenarios_, scenario_files_, event.modified_scenario_ids,
                       event.errors, parse_scenario_content, "scenario");
        poll_directory(playlists_dir_, playlists_, playlist_files_, event.modified_playlist_ids,
                       event.errors, parse_playlist_content, "playlist");
        return event;
    }

    std::vector<ScenarioDefinition> list_scenarios() const override {
        std::vector<ScenarioDefinition> result;
        result.reserve(scenarios_.size());
        for (const auto& entry : scenarios_) {
            result.push_back(entry.second);
        }
        return result;
    }

    Result<ScenarioDefinition> find_scenario(std::string_view id) const override {
        const auto it = scenarios_.find(std::string(id));
        if (it == scenarios_.end()) {
            return Result<ScenarioDefinition>(ErrorCode::NotFound,
                                              "scenario '" + std::string(id) + "' not found");
        }
        return Result<ScenarioDefinition>(it->second);
    }

    std::vector<PlaylistDefinition> list_playlists() const override {
        std::vector<PlaylistDefinition> result;
        result.reserve(playlists_.size());
        for (const auto& entry : playlists_) {
            result.push_back(entry.second);
        }
        return result;
    }

    Result<PlaylistDefinition> find_playlist(std::string_view id) const override {
        const auto it = playlists_.find(std::string(id));
        if (it == playlists_.end()) {
            return Result<PlaylistDefinition>(ErrorCode::NotFound,
                                              "playlist '" + std::string(id) + "' not found");
        }
        return Result<PlaylistDefinition>(it->second);
    }

    Status validate_scenario_file(const std::filesystem::path& path) const override {
        std::string bytes;
        Status read = read_file_bytes(path, bytes);
        if (!read.ok()) {
            return read;
        }
        auto parsed = parse_scenario_content(path, bytes, fnv1a64(bytes));
        if (!parsed.ok()) {
            return Status::error(parsed.error().code, parsed.error().message);
        }
        return Status::ok_status();
    }

private:
    std::filesystem::path scenarios_dir_;
    std::filesystem::path playlists_dir_;
    std::map<std::string, ScenarioDefinition> scenarios_;
    std::map<std::string, PlaylistDefinition> playlists_;
    std::map<std::string, FileRecord> scenario_files_;
    std::map<std::string, FileRecord> playlist_files_;
};

} // namespace

std::unique_ptr<IScenarioRepository> create_scenario_repository() {
    return std::make_unique<ScenarioRepository>();
}

} // namespace aim
