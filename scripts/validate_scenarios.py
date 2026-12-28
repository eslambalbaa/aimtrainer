#!/usr/bin/env python3
"""Validates scenarios/*.json and playlists/*.json against repository contracts."""

from __future__ import annotations

import json
import sys
from pathlib import Path

VALID_MODES = {"clicking", "tracking", "switching"}
VALID_SHAPES = {"sphere", "capsule", "mesh"}
VALID_SPAWN_PATTERNS = {"random_volume", "grid", "arc", "fixed_points"}


def validate_scenario(path: Path) -> list[str]:
    errors: list[str] = []
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        return [f"{path}: invalid JSON: {exc}"]

    if not isinstance(data, dict):
        return [f"{path}: root must be a JSON object"]

    for key in ("schema_version", "id", "name", "mode", "duration_seconds", "targets"):
        if key not in data:
            errors.append(f"{path}: missing required key '{key}'")

    if data.get("schema_version") != 1:
        errors.append(f"{path}: unsupported schema_version '{data.get('schema_version')}' (expected 1)")

    if data.get("mode") not in VALID_MODES:
        errors.append(f"{path}: invalid mode '{data.get('mode')}' (expected one of {sorted(VALID_MODES)})")

    duration = data.get("duration_seconds")
    if not isinstance(duration, (int, float)) or duration <= 0:
        errors.append(f"{path}: duration_seconds must be > 0")

    spawn = data.get("spawn", {})
    if isinstance(spawn, dict) and "pattern" in spawn:
        if spawn["pattern"] not in VALID_SPAWN_PATTERNS:
            errors.append(f"{path}: invalid spawn.pattern '{spawn['pattern']}'")

    targets = data.get("targets")
    if not isinstance(targets, list) or len(targets) == 0:
        errors.append(f"{path}: targets must be a non-empty array")
    else:
        for idx, target in enumerate(targets):
            if not isinstance(target, dict):
                errors.append(f"{path}: targets[{idx}] must be an object")
                continue
            shape = target.get("shape", "sphere")
            if shape not in VALID_SHAPES:
                errors.append(f"{path}: targets[{idx}].shape '{shape}' invalid")
            radius = target.get("radius", 0.35)
            if not isinstance(radius, (int, float)) or radius <= 0:
                errors.append(f"{path}: targets[{idx}].radius must be > 0")
            max_hp = target.get("max_hp", 1.0)
            if not isinstance(max_hp, (int, float)) or max_hp <= 0:
                errors.append(f"{path}: targets[{idx}].max_hp must be > 0")
            movement = target.get("movement", {})
            if not isinstance(movement, dict) or not isinstance(movement.get("type", ""), str) or not movement.get("type"):
                errors.append(f"{path}: targets[{idx}].movement.type must be a non-empty string")

    return errors


def validate_playlist(path: Path, known_scenario_ids: set[str]) -> list[str]:
    errors: list[str] = []
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except Exception as exc:
        return [f"{path}: invalid JSON: {exc}"]

    if not isinstance(data, dict):
        return [f"{path}: root must be a JSON object"]

    for key in ("schema_version", "id", "name", "entries"):
        if key not in data:
            errors.append(f"{path}: missing required key '{key}'")

    if data.get("schema_version") != 1:
        errors.append(f"{path}: unsupported schema_version '{data.get('schema_version')}' (expected 1)")

    entries = data.get("entries")
    if not isinstance(entries, list) or len(entries) == 0:
        errors.append(f"{path}: entries must be a non-empty array")
    else:
        for idx, entry in enumerate(entries):
            if not isinstance(entry, dict):
                errors.append(f"{path}: entries[{idx}] must be an object")
                continue
            sid = entry.get("scenario_id")
            if not isinstance(sid, str) or not sid:
                errors.append(f"{path}: entries[{idx}].scenario_id must be a non-empty string")
            elif known_scenario_ids and sid not in known_scenario_ids:
                errors.append(f"{path}: entries[{idx}].scenario_id '{sid}' not found in scenarios/")
            count = entry.get("play_count", 1)
            if not isinstance(count, int) or count < 1:
                errors.append(f"{path}: entries[{idx}].play_count must be an integer >= 1")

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
