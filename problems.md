# Aimtrainer Bug Report

## 1. Hot-reloading an active scenario while paused leaves the run permanently idle

**Affected code:** `src/app/application.cpp`, `poll_hot_reload()` and `select_and_start_scenario()`

When a hot reload modifies the currently paused scenario, `poll_hot_reload()` calls `select_and_start_scenario(sid, false)`. `load_scenario()` resets the simulation to `RunPhase::Idle`, but the UI remains in `PauseOverlay`. Pressing Resume later calls `resume_from_pause()`, which only changes a phase that is already `Paused`; because the simulation is now `Idle`, the run never resumes.

The reload also has the same underlying state-loss problem for an active scenario in `Idle`.

## 2. Duplicate scenario hot reload can permanently prevent the losing file from becoming active

**Affected code:** `src/scenarios/scenario_repository.cpp`, `poll_directory()`

Initial loading of duplicate IDs rejects the later file and stores a `FileRecord` that is not marked valid. If the original/winning file is later removed or renamed, `poll_directory()` erases the original definition but does not reprocess the previously rejected file.

The rejected file's content hash matches its existing record, so subsequent hot-reload polls skip it. It remains absent from the repository even though it is now the only file with that ID.

## 3. Stats can record invalid run summaries and later silently lose them

**Affected code:** `src/stats/stats_store.cpp`, `record_run()` and `run_to_json()`

`record_run()` does not validate `RunSummary` before serialization or before pushing it into the in-memory history. NaN and infinity values can be encoded or converted to invalid JSON values, the method can still report success, and reopening the store can skip the damaged record as malformed.

There is no validation of required ranges either, so internally inconsistent values such as negative shots, negative kills, or negative durations can be accepted.

## 4. Tracking and clicking mode time is counted beyond the scenario duration at the final step

**Affected code:** `src/simulation/simulation_engine.cpp`, `advance_active_simulation()`

The simulation adds the full frame `dt` to `metrics.time_elapsed_s`, tracking totals, and tracking-on-target totals before clamping `time_elapsed_s` to `scenario.duration_seconds`.

If a frame crosses the duration boundary, elapsed time is truncated but tracking totals still include the entire frame. This makes time-on-target percentages and tracking accuracy depend on frame timing and overstate the final sample interval.

## 5. Unknown movement types are silently converted to static targets

**Affected code:** `src/simulation/simulation_engine.cpp`, `spawn_one_target()`

The movement registry lookup is checked only implicitly. If `movement_registry_->create(arch.movement.type)` returns `NotFound`, `entity.movement` remains null and the target becomes a static target.

Scenario validation accepts arbitrary non-empty movement type strings, so a misspelled or unavailable movement behavior loads successfully and silently changes gameplay instead of producing an error.

## 6. Scenario loading validates too few weapon and arena fields for direct C++ callers

**Affected code:** `src/simulation/simulation_engine.cpp`, `load_scenario()`

`load_scenario()` checks only initialization, target presence, duration, target radius, and target maximum HP. It does not validate:

- `weapon.fire_rate_hz`
- `weapon.damage_per_hit`
- `weapon.spread_rad`
- `weapon.reload_time_s`
- `arena.player_spawn`
- scenario spawn volume and movement parameters

Direct callers can therefore load NaN or non-finite weapon values and receive degenerate weapon behavior, rather than `ValidationFailed`.
