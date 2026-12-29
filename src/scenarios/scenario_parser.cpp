#include "scenario_parser.hpp"

#include "scenario_schema.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <utility>

namespace aim::scenarios {
namespace {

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

} // namespace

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

} // namespace aim::scenarios
