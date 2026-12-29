#!/usr/bin/env python3
"""Validates scenarios/*.json and playlists/*.json against repository JSON schemas."""

from __future__ import annotations

import json
import math
import re
import sys
from pathlib import Path
from typing import Any

ID_PATTERN = re.compile(r"^[a-z0-9_\-]+$")
VALID_MODES = {"clicking", "tracking", "switching"}
VALID_SHAPES = {"sphere", "capsule", "mesh"}
VALID_SPAWN_PATTERNS = {"random_volume", "grid", "arc", "fixed_points"}

SCENARIO_KEYS = {
    "schema_version",
    "id",
    "name",
    "description",
    "author",
    "tags",
    "mode",
    "duration_seconds",
    "countdown_seconds",
    "arena",
    "weapon",
    "spawn",
    "scoring",
    "targets",
}
ARENA_KEYS = {
    "model_asset",
    "room_half_extents",
    "player_spawn",
    "player_initial_yaw_deg",
    "player_initial_pitch_deg",
    "allow_player_movement",
}
WEAPON_KEYS = {
    "automatic",
    "fire_rate_hz",
    "damage_per_hit",
    "continuous_beam",
    "spread_rad",
    "magazine_size",
    "reload_time_s",
}
SPAWN_KEYS = {
    "pattern",
    "volume_min",
    "volume_max",
    "grid_cols",
    "grid_rows",
    "grid_spacing",
    "min_target_separation",
    "simultaneous_targets",
    "respawn_delay_s",
    "fixed_points",
}
SCORING_KEYS = {
    "points_per_hit",
    "points_per_kill",
    "points_per_miss",
    "points_per_second_on_target",
    "multiply_by_accuracy",
}
TARGET_KEYS = {
    "id",
    "shape",
    "radius",
    "half_height",
    "headshot_only",
    "mesh_asset",
    "max_hp",
    "hp_regen_per_sec",
    "regen_delay_s",
    "color",
    "spawn_weight",
    "movement",
}
MOVEMENT_KEYS = {
    "type",
    "speed_min",
    "speed_max",
    "acceleration",
    "direction_change_min_s",
    "direction_change_max_s",
    "amplitude",
    "frequency_hz",
    "gravity",
    "restitution",
    "orbit_radius",
    "vertical_amplitude",
    "extra_params",
}
PLAYLIST_KEYS = {"schema_version", "id", "name", "description", "entries"}
PLAYLIST_ENTRY_KEYS = {"scenario_id", "play_count"}


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _check_allowed_keys(path: Path, obj: dict[str, Any], allowed: set[str], prefix: str, errors: list[str]) -> None:
    for key in obj:
        if key not in allowed:
            field = f"{prefix}.{key}" if prefix else key
            errors.append(f"{path}: {field} is not a recognized field")


def _check_vec(path: Path, value: Any, count: int, field: str, errors: list[str]) -> bool:
    if not isinstance(value, list) or len(value) != count:
        errors.append(f"{path}: {field} must be an array of {count} numbers")
        return False
    for idx, comp in enumerate(value):
        if not _is_number(comp):
            errors.append(f"{path}: {field}[{idx}] must be a finite number")
            return False
    return True


def validate_scenario(path: Path) -> list[str]:
    errors: list[str] = []
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        return [f"{path}: invalid JSON: {exc}"]

    if not isinstance(data, dict):
        return [f"{path}: root must be a JSON object"]

    _check_allowed_keys(path, data, SCENARIO_KEYS, "", errors)

    for key in ("schema_version", "id", "name", "mode", "duration_seconds", "targets"):
        if key not in data:
            errors.append(f"{path}: missing required key '{key}'")

    if not _is_int(data.get("schema_version")) or data.get("schema_version") != 1:
        errors.append(f"{path}: unsupported schema_version '{data.get('schema_version')}' (expected 1)")

    sid = data.get("id")
    if not isinstance(sid, str) or not ID_PATTERN.match(sid):
        errors.append(f"{path}: id must match ^[a-z0-9_\\-]+$")

    name = data.get("name")
    if not isinstance(name, str) or not name:
        errors.append(f"{path}: name must be a non-empty string")

    if data.get("mode") not in VALID_MODES:
        errors.append(f"{path}: invalid mode '{data.get('mode')}' (expected one of {sorted(VALID_MODES)})")

    duration = data.get("duration_seconds")
    if not _is_number(duration) or duration <= 0:
        errors.append(f"{path}: duration_seconds must be > 0")

    if "countdown_seconds" in data:
        cd = data["countdown_seconds"]
        if not _is_number(cd) or cd < 0:
            errors.append(f"{path}: countdown_seconds must be >= 0")

    if "arena" in data:
        arena = data["arena"]
        if not isinstance(arena, dict):
            errors.append(f"{path}: arena must be an object")
        else:
            _check_allowed_keys(path, arena, ARENA_KEYS, "arena", errors)
            if "room_half_extents" in arena and _check_vec(path, arena["room_half_extents"], 3, "arena.room_half_extents", errors):
                for c, val in enumerate(arena["room_half_extents"]):
                    if val <= 0:
                        errors.append(f"{path}: arena.room_half_extents[{c}] must be > 0")
            if "player_spawn" in arena:
                _check_vec(path, arena["player_spawn"], 3, "arena.player_spawn", errors)

    if "weapon" in data:
        weapon = data["weapon"]
        if not isinstance(weapon, dict):
            errors.append(f"{path}: weapon must be an object")
        else:
            _check_allowed_keys(path, weapon, WEAPON_KEYS, "weapon", errors)
            if "fire_rate_hz" in weapon and (not _is_number(weapon["fire_rate_hz"]) or weapon["fire_rate_hz"] <= 0):
                errors.append(f"{path}: weapon.fire_rate_hz must be > 0")
            if "damage_per_hit" in weapon and (not _is_number(weapon["damage_per_hit"]) or weapon["damage_per_hit"] <= 0):
                errors.append(f"{path}: weapon.damage_per_hit must be > 0")
            if "spread_rad" in weapon and (not _is_number(weapon["spread_rad"]) or weapon["spread_rad"] < 0):
                errors.append(f"{path}: weapon.spread_rad must be >= 0")
            if "magazine_size" in weapon and (not _is_int(weapon["magazine_size"]) or weapon["magazine_size"] < 0):
                errors.append(f"{path}: weapon.magazine_size must be an integer >= 0")
            if "reload_time_s" in weapon and (not _is_number(weapon["reload_time_s"]) or weapon["reload_time_s"] < 0):
                errors.append(f"{path}: weapon.reload_time_s must be >= 0")

    if "spawn" in data:
        spawn = data["spawn"]
        if not isinstance(spawn, dict):
            errors.append(f"{path}: spawn must be an object")
        else:
            _check_allowed_keys(path, spawn, SPAWN_KEYS, "spawn", errors)
            if "pattern" in spawn and spawn["pattern"] not in VALID_SPAWN_PATTERNS:
                errors.append(f"{path}: invalid spawn.pattern '{spawn['pattern']}'")
            vmin_ok = "volume_min" in spawn and _check_vec(path, spawn["volume_min"], 3, "spawn.volume_min", errors)
            vmax_ok = "volume_max" in spawn and _check_vec(path, spawn["volume_max"], 3, "spawn.volume_max", errors)
            if vmin_ok and vmax_ok:
                for c in range(3):
                    if spawn["volume_min"][c] > spawn["volume_max"][c]:
                        errors.append(f"{path}: spawn.volume_min[{c}] must be <= volume_max")
            if spawn.get("pattern") == "fixed_points":
                pts = spawn.get("fixed_points")
                if not isinstance(pts, list) or len(pts) == 0:
                    errors.append(f"{path}: spawn.fixed_points must be non-empty when pattern is 'fixed_points'")

    if "scoring" in data:
        scoring = data["scoring"]
        if not isinstance(scoring, dict):
            errors.append(f"{path}: scoring must be an object")
        else:
            _check_allowed_keys(path, scoring, SCORING_KEYS, "scoring", errors)

    targets = data.get("targets")
    if not isinstance(targets, list) or len(targets) == 0:
        errors.append(f"{path}: targets must be a non-empty array")
    else:
        for idx, target in enumerate(targets):
            tprefix = f"targets[{idx}]"
            if not isinstance(target, dict):
                errors.append(f"{path}: {tprefix} must be an object")
                continue
            _check_allowed_keys(path, target, TARGET_KEYS, tprefix, errors)
            if not isinstance(target.get("id"), str) or not target.get("id"):
                errors.append(f"{path}: {tprefix}.id must be a non-empty string")
            shape = target.get("shape", "sphere")
            if shape not in VALID_SHAPES:
                errors.append(f"{path}: {tprefix}.shape '{shape}' invalid")
            radius = target.get("radius", 0.35)
            if not _is_number(radius) or radius <= 0:
                errors.append(f"{path}: {tprefix}.radius must be > 0")
            if "half_height" in target and (not _is_number(target["half_height"]) or target["half_height"] < 0):
                errors.append(f"{path}: {tprefix}.half_height must be >= 0")
            max_hp = target.get("max_hp", 1.0)
            if not _is_number(max_hp) or max_hp <= 0:
                errors.append(f"{path}: {tprefix}.max_hp must be > 0")
            if "color" in target and _check_vec(path, target["color"], 4, f"{tprefix}.color", errors):
                for c, comp in enumerate(target["color"]):
                    if comp < 0.0 or comp > 1.0:
                        errors.append(f"{path}: {tprefix}.color[{c}] must be in [0, 1]")
            if "spawn_weight" in target and (not _is_number(target["spawn_weight"]) or target["spawn_weight"] <= 0):
                errors.append(f"{path}: {tprefix}.spawn_weight must be > 0")

            movement = target.get("movement")
            mprefix = f"{tprefix}.movement"
            if not isinstance(movement, dict):
                errors.append(f"{path}: {mprefix} must be an object")
                continue
            _check_allowed_keys(path, movement, MOVEMENT_KEYS, mprefix, errors)
            if not isinstance(movement.get("type"), str) or not movement.get("type"):
                errors.append(f"{path}: {mprefix}.type must be a non-empty string")
            for non_neg in (
                "speed_min",
                "speed_max",
                "acceleration",
                "direction_change_min_s",
                "direction_change_max_s",
                "amplitude",
                "frequency_hz",
                "gravity",
                "orbit_radius",
                "vertical_amplitude",
            ):
                if non_neg in movement and (not _is_number(movement[non_neg]) or movement[non_neg] < 0):
                    errors.append(f"{path}: {mprefix}.{non_neg} must be >= 0")
            if (
                "speed_min" in movement
                and "speed_max" in movement
                and _is_number(movement["speed_min"])
                and _is_number(movement["speed_max"])
                and movement["speed_min"] > movement["speed_max"]
            ):
                errors.append(f"{path}: {mprefix}.speed_min must be <= speed_max")
            if (
                "direction_change_min_s" in movement
                and "direction_change_max_s" in movement
                and _is_number(movement["direction_change_min_s"])
                and _is_number(movement["direction_change_max_s"])
                and movement["direction_change_min_s"] > movement["direction_change_max_s"]
            ):
                errors.append(f"{path}: {mprefix}.direction_change_min_s must be <= direction_change_max_s")
            if "restitution" in movement:
                rest = movement["restitution"]
                if not _is_number(rest) or rest < 0.0 or rest > 1.5:
                    errors.append(f"{path}: {mprefix}.restitution must be in [0, 1.5]")
            if "extra_params" in movement:
                extra = movement["extra_params"]
                if not isinstance(extra, dict):
                    errors.append(f"{path}: {mprefix}.extra_params must be an object of numbers")
                else:
                    for k, v in extra.items():
                        if not _is_number(v):
                            errors.append(f"{path}: {mprefix}.extra_params.{k} must be a finite number")

    return errors


def validate_playlist(path: Path, known_scenario_ids: set[str]) -> list[str]:
    errors: list[str] = []
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        return [f"{path}: invalid JSON: {exc}"]

    if not isinstance(data, dict):
        return [f"{path}: root must be a JSON object"]

    _check_allowed_keys(path, data, PLAYLIST_KEYS, "", errors)

    for key in ("schema_version", "id", "name", "entries"):
        if key not in data:
            errors.append(f"{path}: missing required key '{key}'")

    if not _is_int(data.get("schema_version")) or data.get("schema_version") != 1:
        errors.append(f"{path}: unsupported schema_version '{data.get('schema_version')}' (expected 1)")

    pid = data.get("id")
    if not isinstance(pid, str) or not ID_PATTERN.match(pid):
        errors.append(f"{path}: id must match ^[a-z0-9_\\-]+$")

    name = data.get("name")
    if not isinstance(name, str) or not name:
        errors.append(f"{path}: name must be a non-empty string")

    entries = data.get("entries")
    if not isinstance(entries, list) or len(entries) == 0:
        errors.append(f"{path}: entries must be a non-empty array")
    else:
        for idx, entry in enumerate(entries):
            eprefix = f"entries[{idx}]"
            if not isinstance(entry, dict):
                errors.append(f"{path}: {eprefix} must be an object")
                continue
            _check_allowed_keys(path, entry, PLAYLIST_ENTRY_KEYS, eprefix, errors)
            sid = entry.get("scenario_id")
            if not isinstance(sid, str) or not sid:
                errors.append(f"{path}: {eprefix}.scenario_id must be a non-empty string")
            elif known_scenario_ids and sid not in known_scenario_ids:
                errors.append(f"{path}: {eprefix}.scenario_id '{sid}' not found in scenarios/")
            count = entry.get("play_count", 1)
            if not _is_int(count) or count < 1:
                errors.append(f"{path}: {eprefix}.play_count must be an integer >= 1")

    return errors


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    scenarios_dir = repo_root / "scenarios"
    playlists_dir = repo_root / "playlists"

    all_errors: list[str] = []
    scenario_ids: set[str] = set()

    if scenarios_dir.exists():
        for path in sorted(scenarios_dir.glob("*.json")):
            errs = validate_scenario(path)
            all_errors.extend(errs)
            if not errs:
                data = json.loads(path.read_text(encoding="utf-8"))
                sid = data["id"]
                if sid in scenario_ids:
                    all_errors.append(f"{path}: duplicate scenario id '{sid}'")
                scenario_ids.add(sid)

    if playlists_dir.exists():
        for path in sorted(playlists_dir.glob("*.json")):
            all_errors.extend(validate_playlist(path, scenario_ids))

    if all_errors:
        for err in all_errors:
            sys.stderr.write(f"[ERROR] {err}\n")
        return 1

    print(f"Validated {len(scenario_ids)} scenario(s) and playlists cleanly.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
