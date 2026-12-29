# Aimtrainer Deep Audit Report (`problems2.md`)

**Audit Scope:** Full static and data-level audit across `include/`, `src/`, `libs/vkforge/`, `shaders/`, `scenarios/`, `playlists/`, `assets/models/*.glb`, `scripts/`, `tests/`, `user_data/`, and formatting/linting configs (`.clang-format`, `.clang-tidy`).  
**Note:** No bugs were fixed; this document records all verified defects, layout issues, and style/theme non-adherence findings, including unresolved items previously logged in `problems.md`.

---

## Summary by Category

| Category | Count | Key Impact |
| :--- | :---: | :--- |
| 1. Gameplay, Physics, Hitbox & Scenario Bugs | 18 | Broken movement in 8+ shipped drills, visual/hitbox mismatches, tracking exploits, state-machine deadlocks |
| 2. UI Layout, Responsiveness & HiDPI Scaling Bugs | 16 | Clipped controls/text, overlapping HUD pills, broken modals on HiDPI/smaller viewports, dead screens |
| 3. UI Theme, Visual & Code Styling Non-Adherence | 10 | Drifting theme tokens, inconsistent buttons, 106 `.clang-format` violations across 11 files, `.clang-tidy` naming drift |
| 4. Vulkan Renderer, Shaders & 3D Asset Bugs | 11 | Missing Sync2 pass barrier, minimize/restore black-screen freeze, diverged shaders, viewmodel/open-sky AO bugs |
| 5. App Lifecycle, Platform/Input, Config, Audio & Stats Bugs | 18 | Placebo settings, non-English keyboard broken hotkeys, disk thrashing on slider drag, CLI clobbering config |

---

## 1. Gameplay, Physics, Hitbox & Scenario Bugs

### 1.1 `SineOrbitMovement` is broken by `spawn.volume` clamping (`smooth_tracking`, `centering_180`)
- **Severity:** Critical
- **Affected code & data:** `src/scenarios/movement.cpp` (`SineOrbitMovement::sample_position`, lines 302–313), `scenarios/smooth_tracking.json`, `scenarios/centering_180.json`
- **Details:** `SineOrbitMovement` computes a circle centered on `bounds.player_position` (`(0, 1.7, 8.0)`) with radius `orbit_radius` (`8.0m` / `7.2m`), then clamps the resulting position to `bounds.world_bounds` (`scenario.spawn.volume`):
  - In `smooth_tracking.json` (`volume_min: [-1.0, 2.0, -5.0]`, `volume_max: [1.0, 3.0, -4.0]`, `orbit_radius: 8.0`):
    - `x = 8.0 * cos(angle)` spans `[-8, +8]` and is immediately clamped to `[-1.0, +1.0]`, pinning the orb motionless at `x = ±1.0` for ~90% of the orbit.
    - `z = 8.0 + 8.0 * sin(angle)` spans `[0.0, 16.0]` and is clamped to `volume_max.z = -4.0` for 100% of the run.
  - In `centering_180.json` (`volume_min: [-8.0, 1.5, -4.8]`, `volume_max: [8.0, 1.8, -4.4]`, `orbit_radius: 7.2`):
    - `z = 8.0 + 7.2 * sin(angle)` is always in `[+0.8, +15.2]`, so it is permanently flattened against `z = -4.4` rather than orbiting the player.

### 1.2 `CrouchStrafeMovement` cannot crouch in any shipped crouch scenario
- **Severity:** Critical
- **Affected code & data:** `src/scenarios/movement.cpp` (`CrouchStrafeMovement::update`, lines 357–390), `scenarios/close_fast_strafes.json`, `scenarios/desert_crouch_duels.json`, `scenarios/desert_patrol_switch.json`
- **Details:** On `reset()`, `base_y_` is set to the target's spawn Y inside `[volume_min.y, volume_max.y]`. When crouching, `state.position.y = base_y_ - crouch_depth` (`0.34m–0.36m` downward) is immediately clamped back to `[box.min.y, box.max.y]` (line 387). In all three shipped `crouch_strafe` scenarios, the vertical spawn volume thickness is only `0.04m–0.05m`:
  - `close_fast_strafes.json`: `y` in `[0.92, 0.96]`, `vertical_amplitude: 0.36`
  - `desert_crouch_duels.json`: `y` in `[0.90, 0.95]`, `vertical_amplitude: 0.34`
  - `desert_patrol_switch.json`: `y` in `[0.90, 0.95]`, `vertical_amplitude: 0.34`
  
  As a result, 85–100% of the crouch motion is silently clamped away and bots barely move vertically.

### 1.3 `JigglePeekMovement` permanently freezes bots against the side boundary
- **Severity:** Critical
- **Affected code & data:** `src/scenarios/movement.cpp` (`JigglePeekMovement::update`, lines 460–483), `scenarios/tactical_peekers.json`, `scenarios/headshot_micro_bots.json`, `scenarios/desert_patrol_switch.json`
- **Details:** `target_x = exposed_ ? (anchor_x_ + peek_dir_ * peek_dist_) : anchor_x_` is never clamped to `[box.min.x, box.max.x]`. Whenever a bot spawns within `peek_dist_` (`1.6m–1.8m`) of a horizontal wall and peeks outward (occurring on 24%–35% of spawns in the shipped jiggle-peek drills), `clamp_position()` pins `state.position.x` to `box.min.x`/`box.max.x` every frame while `std::fabs(target_x - state.position.x) > 0.04f` remains permanently true. `hold_timer_` never decrements and `exposed_` never toggles back, leaving the bot frozen at the edge for its entire lifetime.

### 1.4 `"arc"` spawn pattern is flattened onto a flat plane by `StaticMovement::reset()`
- **Severity:** High
- **Affected code & data:** `src/simulation/simulation_engine.cpp` (`pick_spawn_position`, lines 747–776; `spawn_one_target`, lines 820–827), `src/scenarios/movement.cpp` (`StaticMovement::reset`, line 74), `scenarios/wide_angle_flicks.json`, `scenarios/pokeball_switch.json`
- **Details:** Arc spawning computes positions on a circle around `player_spawn`: `z = origin.z - cos(a) * radius`. Away from center (`a != 0`), `z` moves closer to the player and exceeds `spawn.volume.max.z`:
  - `wide_angle_flicks.json` (`player_spawn.z = 7.5`, `volume_max.z = -2.5`): outer arc points reach `z = -0.87`, then `StaticMovement::reset()` clamps them back to `z = -2.5`.
  - `pokeball_switch.json` (`player_spawn.z = 8.0`, `volume_max.z = -4.0`): outer arc points reach `z = -3.18`, clamped back to `z = -4.0`.
  
  This destroys the constant-distance arc geometry.

### 1.5 Visual mesh vs. hitbox mismatch on `tile_frenzy` (`target_tile.glb`)
- **Severity:** High
- **Affected code & data:** `scenarios/tile_frenzy.json`, `src/app/application.cpp` (`build_scene_frame`, lines 768–770), `src/simulation/hit_detection.hpp` (`intersect_target`, lines 110–113), `assets/models/target_tile.glb`
- **Details:** `target_tile.glb` is a square bevelled wall tile with local bounds `[-1, -1, -0.2]` to `[+1, +1, +0.21]`, rendered with `scale = {0.52, 0.52, 0.52}` (`1.04m × 1.04m` face, corner radius `0.735m`, thickness `0.21m`). However, `tile_frenzy.json` configures `"shape": "sphere"` with `"radius": 0.52`. All four visible corners of every tile (~21.5% of the visible square face) cannot be hit, while empty space up to `0.41m` in front/behind the thin tile edge falsely registers hits.

### 1.6 Visual mesh vs. capsule hitbox mismatch on `target_bot.glb` (and no headshot hitbox in `headshot_micro_bots`)
- **Severity:** High
- **Affected code & data:** `src/app/application.cpp` (`build_scene_frame`, lines 753–761), `src/simulation/hit_detection.hpp` (lines 115–121), `assets/models/target_bot.glb`, `scenarios/headshot_micro_bots.json`
- **Details:**
  - `target_bot.glb` has local bounds `x ∈ [-0.492, +0.492]`, `y ∈ [-1, +1]`, `z ∈ [-0.278, +0.278]`. `build_scene_frame()` uniformly scales textured humanoids by `vertical = t.half_height + t.radius`, ignoring `t.radius` for horizontal width. For standard bot scenarios (`radius=0.34, half_height=0.56, vertical=0.90`), visible shoulders extend to `±0.443m` (+30% wider than the `0.34m` capsule radius), while the capsule extends `0.09m` deeper in Z than the visual torso (`0.250m`). For `headshot_micro_bots.json` (`radius=0.28, half_height=0.52, vertical=0.80`), visual width is `±0.394m` (+41% wider than the hitbox).
  - `headshot_micro_bots.json` is named *"Headshot Micro Bots"* and tagged `"headshot"`, but uses a full-body 1-HP capsule (`half_height=0.52`, `radius=0.28`) with no head-zone detection; shooting the bot's legs/feet registers a kill.

### 1.7 Grid spawn clamping (`tile_frenzy`) and slot overflow / duplicate occupation bugs
- **Severity:** High
- **Affected code & data:** `src/simulation/simulation_engine.cpp` (`build_grid_slots`, lines 669–686; `pick_spawn_position`, lines 710–727), `scenarios/tile_frenzy.json`
- **Details:**
  - `build_grid_slots()` ignores `spawn.volume.min`/`max` extents and computes `center ± (rows-1)*grid_spacing*0.5`, which `StaticMovement::reset()` then clamps to `spawn.volume`. In `tile_frenzy.json` (`volume_min.y=0.8`, `volume_max.y=4.6`, `grid_rows=4`, `grid_spacing=1.28`), rows 0 and 3 compute to `y = 0.78` and `y = 4.62`, slightly squashing the top/bottom grid rows onto the bounds.
  - If `simultaneous_targets > grid_cols * grid_rows`, `free_slots` is empty and `last_killed_slot_` is unset during initial spawn, causing execution to fall through to `random_volume` spawning outside the grid.
  - When `free_slots.empty() && last_killed_slot_.has_value()` (line 719), it pushes `*last_killed_slot_` without checking if that slot is already occupied (possible when `respawn_delay_s > 0` or multiple kills occur).

### 1.8 Tracking accuracy / Time-on-Target can be exploited when not holding fire or while reloading
- **Severity:** High
- **Affected code:** `src/simulation/simulation_engine.cpp` (`process_tracking_step`, lines 403–415)
- **Details:** `metrics_.tracking_total_time_s += dt` is placed *after* `if (!engaged || metrics_.reloading) return;`. For any tracking drill with `continuous_beam: false` or `magazine_size > 0`, releasing LMB when off-target (or while reloading) freezes the denominator `tracking_total_time_s`, allowing players to inflate accuracy/ToT toward 100% by only holding LMB while already on target.

### 1.9 Tracking and clicking mode time is counted beyond scenario duration on the final step *(from `problems.md` #4, still present)*
- **Severity:** Medium
- **Affected code:** `src/simulation/simulation_engine.cpp` (`advance_active_simulation`, lines 340–380)
- **Details:** The full unclamped frame `dt` is applied to movement, tracking totals (`tracking_total_time_s`, `tracking_time_on_target_s`), and weapon ticks before clamping `metrics_.time_elapsed_s` to `scenario_->duration_seconds`. Frames crossing the duration boundary over-accumulate tracking time and can fire extra tracking ticks past the end of the run.

### 1.10 Automatic fire rate is frame-rate dependent due to cooldown clamping
- **Severity:** Medium
- **Affected code:** `src/simulation/simulation_engine.cpp` (`advance_active_simulation`, line 364; `process_weapon_fire`, line 485)
- **Details:** `fire_cooldown_s_` is clamped to `0.0f` (`std::max(0.0f, fire_cooldown_s_ - dt)`) instead of preserving negative overshoot (`fire_cooldown_s_ += 1.0f / fire_rate_hz`). At lower frame rates, automatic weapons in `switching` or `automatic: true` drills lose effective fire rate (quantized to whole frame intervals).

### 1.11 Tracking mode never emits `ShotFired`, breaking weapon recoil and muzzle flash consistency
- **Severity:** Medium
- **Affected code:** `src/simulation/simulation_engine.cpp` (`process_tracking_step`, lines 422–462), `src/app/application.cpp` (`run`, lines 1008–1025)
- **Details:** `process_tracking_step()` increments `metrics_.shots_fired` on each tick, but never emits `SimEvent::Type::ShotFired` (only `TrackingTickHit` / `TrackingTickMiss`). In `application.cpp`, `vm_muzzle_flash_` is only triggered by `ShotFired` and `vm_recoil_` is only triggered on `TrackingTickHit`, so firing in tracking mode produces zero muzzle flash and zero recoil while off-target.

### 1.12 `average_ttk_ms` and `best_ttk_ms` are always `0 ms` on all 1-HP clicking scenarios
- **Severity:** Medium
- **Affected code & data:** `src/simulation/simulation_engine.cpp` (`apply_damage_to_target`, lines 517–543), `src/stats/stats_store.cpp` (`aggregate_for_scenario`, lines 304–308), `src/ui/imgui_ui.cpp` (lines 1077, 1437, 1684, 1756), `user_data/stats/runs.jsonl`
- **Details:** `first_damage_time_s` is recorded on the first hit, and `ttk_ms = (time_elapsed_s - *first_damage_time_s) * 1000.0`. On every 1-HP scenario (`gridshot`, `microflick`, `sixshot_precision`, `tile_frenzy`, `popcorn_clicking`, `wide_angle_flicks`, `pasu_dynamic`, `tactical_peekers`, `headshot_micro_bots`), first hit and kill occur on the same tick, producing `0.0 ms` (verified in `user_data/stats/runs.jsonl`). The UI displays this literally as `Avg TTK: 0 ms` / `BEST TTK 0 ms` instead of `N/A` or measuring time-since-spawn / inter-kill time.

### 1.13 `allow_player_movement` is defined in schema/config/structs but completely unimplemented
- **Severity:** Medium
- **Affected code:** `include/core/i_scenario.hpp` (line 75), `scenarios/schema/scenario.schema.json` (line 26), `src/scenarios/scenario_repository.cpp` (lines 459, 791), `src/simulation/simulation_engine.cpp`
- **Details:** `ArenaSpec::allow_player_movement` is parsed and validated, and `W/A/S/D` keys are mapped in `InputSnapshot`, but `SimulationEngine::step()` never checks `allow_player_movement` or updates `camera_.position`.

### 1.14 Ignored movement parameters in shipped scenario JSONs
- **Severity:** Low
- **Affected code & data:** `src/scenarios/movement.cpp`, `scenarios/b180t_cylinders.json`, `scenarios/pasu_dynamic.json`, `scenarios/vertical_long_strafes.json`, `scenarios/target_switch.json`, `scenarios/headshot_micro_bots.json`
- **Details:**
  - `b180t_cylinders.json` (`amplitude: 3.3`), `pasu_dynamic.json` (`amplitude: 2.1`), and `vertical_long_strafes.json` (`amplitude: 3.2`) specify `amplitude` on `popcorn`, which `PopcornMovement` completely ignores (it derives apex solely from `bounds.world_bounds` height).
  - `target_switch.json` specifies `amplitude: 1.2` on `bounce`, which `BounceMovement` ignores.
  - `headshot_micro_bots.json` specifies `acceleration: 42.0` on `jiggle_peek`, which `JigglePeekMovement` ignores (constant velocity step).

### 1.15 Unknown movement types silently degrade to static targets *(from `problems.md` #5, still present)*
- **Severity:** Medium
- **Affected code:** `src/simulation/simulation_engine.cpp` (`spawn_one_target`, lines 821–828), `src/scenarios/scenario_repository.cpp` (`validate_movement`, line 417)
- **Details:** Neither schema validation nor `load_scenario()` verifies that `arch.movement.type` exists in `IMovementRegistry`. Misspelled or unavailable types fail `create()` silently and leave `entity.movement == nullptr`, turning the target static.

### 1.16 Insufficient validation in `SimulationEngine::load_scenario()` and `ScenarioRepository` *(extends `problems.md` #6)*
- **Severity:** Medium
- **Affected code:** `src/simulation/simulation_engine.cpp` (`load_scenario`, lines 98–125), `src/scenarios/scenario_repository.cpp` (`validate_spawn`, `validate_arena`, `validate_target`, `validate_playlist_schema`)
- **Details:**
  - `SimulationEngine::load_scenario()` does not validate `weapon.fire_rate_hz`, `damage_per_hit`, `spread_rad`, `reload_time_s`, `arena.player_spawn`, `spawn.volume`, or movement params. Passing `NaN` for `fire_rate_hz` causes `std::max(NaN, 0.1f)` to return `NaN` in `process_weapon_fire()`.
  - `ScenarioRepository` does not validate `volume_min <= volume_max` (an inverted volume makes `AABB::valid() == false`, disabling all boundary clamping in `movement.cpp` and letting `BounceMovement` targets escape to infinity), does not check `room_half_extents > 0`, does not require non-empty `fixed_points` when `pattern == "fixed_points"`, and does not verify playlist `entries[].scenario_id` exist in loaded scenarios.

### 1.17 Hot-reloading a paused scenario leaves the run permanently stuck in `Idle` *(from `problems.md` #1, still present)*
- **Severity:** High
- **Affected code:** `src/app/application.cpp` (`poll_hot_reload`, lines 680–690; `select_and_start_scenario`, lines 460–478; `resume_from_pause`, lines 448–458)
- **Details:** Hot-reloading the active scenario while `Paused` calls `select_and_start_scenario(sid, false)`, resetting the simulation to `RunPhase::Idle` while `screen_` stays `UiScreen::PauseOverlay`. Clicking Resume calls `simulation_->set_paused(false)`, which is a no-op when `phase == Idle`, leaving the player stuck in an un-resumable `Idle` state on `InGameHud`.

### 1.18 `abort_run()` records a 0-second `last_run_summary_` if aborted while paused during `Countdown`
- **Severity:** Low
- **Affected code:** `src/simulation/simulation_engine.cpp` (`abort_run`, lines 153–159)
- **Details:** `if (metrics_.phase == RunPhase::Active || metrics_.phase == RunPhase::Paused)` does not check `phase_before_pause_ != RunPhase::Countdown`, overwriting `last_run_summary_` with an unstarted 0-second summary.

---

## 2. UI Layout, Responsiveness & HiDPI Scaling Bugs

### 2.1 Pervasive inconsistent `ui_scale_` (HiDPI) scaling across screens
- **Severity:** High
- **Affected code:** `src/ui/imgui_ui.cpp` (lines 177–218, 634–731, 943–1095, 1152–1179, 1198–1318, 1400–1461, 1474–1648, 1665–1778)
- **Details:** `apply_modern_theme()` calls `style.ScaleAllSizes(scale)` and `load_fonts()` scales all fonts by `ui_scale_`, yet most window sizes, widget widths, paddings, chart heights, and HUD offsets are hardcoded in unscaled pixels while adjacent widgets *are* multiplied by `ui_scale_`. At 125%–200% Windows display scaling:
  - **`render_post_run_summary` (line 1400):** Fixed `ImVec2(580.0f, 455.0f)` with `ImGuiWindowFlags_NoResize` clips the sparkline and pushes the bottom action buttons outside the modal. Even at `1.25x` scale, the 3 buttons (`165 + 170 + 170 = 505px` + scaled `ItemSpacing` + `2 * 20 * scale` padding) exceed `580px` horizontally, clipping `"Scenario Browser"`.
  - **`render_playlist_runner` (line 1152):** Fixed `ImVec2(480.0f, 260.0f)` (`NoResize`) with unscaled `200x40` / `140x40` buttons.
  - **`render_in_game_hud` countdown circle (line 1244):** Circle radius is hardcoded `34.0f` at `center.y - 84.0f`, while the digit inside uses `font_title_` (`34.0f * ui_scale_`). At `1.5x–2.0x` scale (`51px–68px` glyph height), the countdown number overflows outside the circle.
  - **`render_stats_history` charts (lines 1705–1722):** Child containers have fixed height `168.0f` and sparklines `120.0f`. At `ui_scale_ >= 1.5`, scaled `WindowPadding.y` (`54px`) + label + `ItemSpacing` + `120px` chart exceeds `168px`, causing vertical clipping/scrollbars inside the chart boxes.
  - **`begin_app_shell` (line 704):** `PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28.0f, 24.0f))` overrides the scaled theme padding with unscaled pixels, and sidebar `Dummy()` spacings and the active-tab bar (`btn_pos.y + 7.0f`, width `3.5f`) are unscaled.
  - **`render_settings` (lines 1476–1640) & `render_scenario_browser` (lines 943, 1039, 1094):** All slider/input/combo widths (`220–360px`), preview box (`210x130`), and buttons (`190x40`, `220x44`) are unscaled.
  - **`render_mode_badge` (lines 717–731) & `draw_sparkline` (lines 177–218):** Padding, rounding, and dot radii are unscaled.

### 2.2 Dashboard `##QuickLoadout` bar clips both vertically and horizontally
- **Severity:** High
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_main_menu`, lines 751–784)
- **Details:**
  - **Vertical clipping:** `loadout_h` is `58 * ui_scale_`, while `2 * WindowPadding.y` (`36 * ui_scale_`) + `ImGui::GetFrameHeight()` (`32 * ui_scale_`) = `68 * ui_scale_`. `top_pad` clamps to `0.0f` and the controls overflow/clip against the bottom border of `##QuickLoadout` (which sets `ImGuiWindowFlags_NoScrollbar`).
  - **Horizontal clipping:** `"ARENA"` + `235*s` combo + `18*s` gap + `"Show Weapon (V)"` checkbox + `14*s` gap + `215*s` combo are placed on a single non-wrapping `SameLine` row (~`740 * ui_scale_` wide). Combined with the `248 * ui_scale_` sidebar and canvas padding, any viewport narrower than ~`1050 * ui_scale_` (e.g. `1920×1080` at 150% Windows DPI scaling, or windowed `1024×768`) clips the Weapon dropdown completely off the right edge with no scrollbar.

### 2.3 Dashboard `##PlRow` (Starter Playlists) clips wrapped descriptions vertically
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_main_menu`, lines 900–934)
- **Details:** Each playlist row has fixed height `pl_row_h = 76 * ui_scale_` with `ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse`. Vertical content requires `WindowPadding.y * 2` (`36*s`) + `font_heading_` (`22*s`) + `ItemSpacing.y` (`10*s`) + 1–2 wrapped lines of `16*s` description (`84*s` to `100*s`), clipping the second line of descriptions (e.g., *Complete Aim Benchmark*, *Tactical FPS Routine*).

### 2.4 Dashboard `##Card` titles overflow and footer overlaps description / bottom padding
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_main_menu`, lines 824–885)
- **Details:**
  - Scenario names (line 842) use `font_heading_` (`22*s`) with `ImGui::TextUnformatted` (no wrapping or clip rect), so long titles like *"B180T Bouncing Cylinders"* or *"Wide-Angle Range Flicks"* clip abruptly at the card border on narrower widths.
  - `desc_h` enforces `std::max(GetTextLineHeight() * 2.0f, GetContentRegionAvail().y - footer_reserve)`, and then `SetCursorPosY(card_h - footer_reserve + 6*s)` manually repositions the cursor; when space is tight, the PB stats line can collide with `##Desc`, and `SetCursorPosY(card_h - btn_h - 12*s)` places the bottom of `"Launch Drill"` inside the `18*s` bottom `WindowPadding` zone.
  - Hardcoded cap of 9 cards (`if (idx >= 9) break;`) leaves an orphan single card on row 5 whenever the grid switches to 2 columns (`avail_w < 860 * ui_scale_`).

### 2.5 `render_mode_badge()` violates ImGui cursor advancement contract
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_mode_badge`, lines 717–731; `render_post_run_summary`, lines 1409–1410)
- **Details:** `render_mode_badge()` uses `ImGui::SetCursorScreenPos()` to jump past the badge without submitting a bounding item (`ImGui::Dummy`), leaving ImGui's parent layout bounds unaware of the cursor jump. In `render_post_run_summary()`, it is immediately followed by `ImGui::NewLine()` with no item submitted, which causes layout height drift and can trigger Dear ImGui's `SetCursorPos` boundary validation assertion in debug builds.

### 2.6 Scenario Browser filter bar overflows horizontally on narrow / HiDPI viewports
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_scenario_browser`, lines 943–965)
- **Details:** Search input (`320px`) + `All` + `Clicking` + `Tracking` + `Switching` + `Reload JSON` are chained via `ImGui::SameLine()` on a single line with no width check or wrapping, clipping `Switching` and `Reload JSON` off the right edge on smaller windows or HiDPI displays.

### 2.7 Scenario Browser tag row overflows horizontally without wrapping
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_scenario_browser`, lines 1054–1063)
- **Details:** Every tag in `selected_scenario->tags` is placed on one line with `ImGui::SameLine()`. Scenarios with 5–6 tags (e.g., `desert_crouch_duels`, `b180t_cylinders`, `air_celestial_tracking`) overflow past the right edge of `##ScenarioDetail`.

### 2.8 Scenario Browser shows bogus *"No scenarios match the current filter."* when changing filters
- **Severity:** High
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_scenario_browser`, lines 976–1103)
- **Details:** If a scenario is already selected (e.g., `gridshot` in `Clicking`) and the user switches the mode filter to `Tracking` (or types a search query excluding `gridshot`), `selected_scenario_id_` is non-empty so it is never updated to the first matching scenario; `selected_scenario` stays `nullptr`, and the detail panel displays *"No scenarios match the current filter."* even though matching scenarios are clearly populated in the left list.

### 2.9 `Stats & Progression` scenario dropdown shows raw `scenario_id` instead of display name, lacks `PushID`, and does not recover from deleted scenarios
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_stats_history`, lines 1661–1675)
- **Details:** `ImGui::BeginCombo("Scenario", stats_scenario_id_.c_str())` renders the raw internal ID (e.g. `air_celestial_tracking`) as the preview label while the dropdown options display `s.name` (*"Air Glide Tracking"*). `ImGui::Selectable(s.name.c_str(), sel)` lacks `PushID(s.id.c_str())` (ID collision if two scenarios share a display name). If the selected scenario is deleted via hot-reload, `stats_scenario_id_` remains stale forever. Similarly, the `Playlists` tab in Scenario Browser (line 1126) lists raw `entry.scenario_id` instead of scenario display names.

### 2.10 `Stats & Progression` Recent Runs table collapses vertically on shorter / HiDPI viewports
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_stats_history`, lines 1728–1761)
- **Details:** `ImGui::BeginTable("##RecentRunsTable", 5, ... | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 0.0f))` relies on remaining height inside `##MainCanvas` with no minimum height floor. On 720p or HiDPI viewports after title, combo, stats text, and the `168px` chart row, the table shrinks to 0–2 visible rows instead of letting `##MainCanvas` scroll cleanly.

### 2.11 In-Game HUD elements overlap on narrow windows or with long toasts
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_in_game_hud`, lines 1198–1318; `render_toasts`, lines 1781–1797)
- **Details:**
  - `##HudTopPill` (top-center, `y=18`) and `##PerfBadge` (top-right, `y=18`) have no responsive positioning or collision avoidance and overlap at narrow widths / high DPI.
  - `##Toasts` (bottom-right, `y = height - 18`) uses `ImGuiWindowFlags_AlwaysAutoResize` with no max-width constraint and no `TextWrapped`. Long error messages (e.g. JSON validation errors with full file paths) stretch horizontally across the screen, overlapping `##AmmoPill` (bottom-center) and `##HudHints` (bottom-left).

### 2.12 `PauseOverlay` allows mouse-drag jitter (`ImGuiWindowFlags_NoMove` missing) and leaves HUD pills un-dimmed above backdrop
- **Severity:** Low
- **Affected code:** `src/ui/imgui_ui.cpp` (`build_frame`, lines 555–558; `render_pause_overlay`, lines 1320–1333)
- **Details:**
  - `render_pause_overlay()` sets `ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ...)` without `ImGuiWindowFlags_NoMove`, so dragging the `"Paused"` title bar fights the pinned position. (Same for `PostRunSummary` and `PlaylistRunner`.)
  - The pause dim backdrop is drawn on `GetBackgroundDrawList()`, which renders *behind* the ImGui HUD windows (`##HudTopPill`, `##PerfBadge`, `##AmmoPill`, `##Countdown`), so the crosshair is dimmed while HUD telemetry pills stay full brightness.

### 2.13 `UiScreen::PlaylistRunner` is unreachable dead UI, and active playlists have no progress HUD/summary
- **Severity:** Medium
- **Affected code:** `include/core/i_ui.hpp` (line 22), `src/ui/imgui_ui.cpp` (`render_playlist_runner`, lines 1150–1180; `render_post_run_summary`, lines 1456–1461), `src/app/application.cpp`
- **Details:** Nothing in the codebase ever sets `screen_ = UiScreen::PlaylistRunner`. Meanwhile, during an active playlist run, neither `InGameHud` nor `PostRunSummary` displays the playlist name, drill index (`2 / 5`), or repeat count (`1 / 2`) — `PostRunSummary` only shows a bare `"Next in Playlist"` button.

### 2.14 Sidebar active profile string risks clipping at large `cm/360` values or small window heights
- **Severity:** Low
- **Affected code:** `src/ui/imgui_ui.cpp` (`begin_app_shell`, lines 682–699)
- **Details:** `"%.1f cm/360  |  %.0f FOV"` inside `248 * ui_scale_` sidebar with `14 * ui_scale_` indent has tight horizontal margin when `cm_per_360 >= 100` (especially if the vertical scrollbar appears when a paused drill button is visible on short windows).

### 2.15 `Settings -> Video` leaves weapon model & FOV controls enabled when viewmodel is disabled
- **Severity:** Low
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_settings`, lines 1610–1618)
- **Details:** Unlike Dashboard (`##QuickLoadout`, line 774) and `PauseOverlay` (line 1359), `Settings -> Video` does not hide or `BeginDisabled()` the `"Weapon Model"` and `"Viewmodel FOV"` controls when `"Show Weapon Viewmodel (V)"` is unchecked.

### 2.16 UI scale (`ui_scale_`) is never updated on runtime monitor DPI changes
- **Severity:** Low
- **Affected code:** `src/ui/imgui_ui.cpp` (`initialize`, line 449), `src/platform/platform_sdl3.cpp`
- **Details:** `ui_scale_` is sampled once during `initialize()`. Moving the window between monitors with different DPI scales (e.g., 100% laptop screen vs. 150% 4K monitor) leaves the UI permanently mis-scaled.

---

## 3. UI Theme, Visual & Code Styling Non-Adherence

### 3.1 Hardcoded magic colors drift away from the defined theme palette in `imgui_ui.cpp`
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`apply_modern_theme`, lines 146–175; `mode_accent_color`, lines 57–67; and scattered inline `ImVec4`/`IM_COL32` literals)
- **Details:** Instead of referencing centralized theme color constants, widgets hardcode inconsistent RGB values for the same semantic accents:
  - **Emerald Mint:** Theme (`ImGuiCol_CheckMark`, `Tracking` badge) uses `(0.06, 0.82, 0.56)`; `"Resume Paused Drill"` uses `(0.06, 0.72, 0.56)` / hover `(0.06, 0.85, 0.62)`; HUD `ACC >= 85%`, `PerfBadge`, and `"NEW PERSONAL BEST!"` use `(0.06, 0.85, 0.58)`; sparklines use `IM_COL32(16, 210, 145, 255)` (`0.063, 0.824, 0.569`).
  - **Electric Cyan:** Theme uses `(0.13, 0.83, 0.93)`; hover/header uses `(0.13, 0.74, 0.86)`; sidebar bar, countdown ring, and sparkline use `IM_COL32(34, 211, 238, ...)`.
  - **Warm Amber/Coral:** `Switching` badge uses `(0.98, 0.52, 0.24)`; HUD `KILLS` uses `(0.98, 0.62, 0.30)`; HUD `RELOADING...` uses `(0.98, 0.78, 0.22)`.
  - **Dark Surfaces:** Card/chart/preview/backdrop backgrounds hardcode distinct dark blues (`IM_COL32(6,9,15,...)`, `(10,14,22,...)`, `(12,16,24,...)`, `(22,27,36,...)`) instead of theme colors.

### 3.2 Inconsistent button styling and incomplete state overrides across screens
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (lines 694–699, 876–882, 924–929, 1091–1097, 1130–1134, 1344–1349, 1454–1458)
- **Details:**
  - `"Start Playlist"` on Dashboard (line 924) has custom cyan translucent fill (`0.22`/`0.40`, no border), whereas `"Start Playlist"` in Scenario Browser -> Playlists tab (line 1130) uses plain default grey `ImGuiCol_Button`.
  - `"Launch Drill"` on Dashboard (line 876) overrides `Button` (`0.22`), `ButtonHovered` (`0.42`), and `Border` (`0.55`), whereas `"Play Scenario"` in Scenario Browser (line 1091) uses different alphas (`0.28`/`0.48`) and omits `Border`.
  - `"Play Again"` on `PostRunSummary` (line 1454) overrides only `ImGuiCol_Button`, forgetting `ButtonHovered` and `Border`.
  - `"Quit Desktop"` on Sidebar (line 694) overrides `Button` and `ButtonHovered` in crimson red, but forgets `ButtonActive` — clicking it flashes **cyan** from the global `ImGuiCol_ButtonActive`!
  - `PauseOverlay`, `PostRunSummary`, and `PlaylistRunner` use standard ImGui title-barred windows, clashing with the custom frameless glass aesthetic used across the rest of the application.

### 3.3 Non-interactive scenario tags rendered as clickable buttons
- **Severity:** Low
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_scenario_browser`, line 1058)
- **Details:** Tags are drawn with `ImGui::SmallButton(tag.c_str())` and ignore the return value, giving hover/active button affordance for elements that perform no action (unlike `render_mode_badge`, which renders a styled pill).

### 3.4 All toast notifications (including fatal/parse/save errors) render in info cyan
- **Severity:** Low
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_toasts`, line 1793), `src/app/application.cpp` (`push_toast`)
- **Details:** Errors such as `"JSON error: ..."`, `"Failed to load scenario: ..."`, `"Stats save failed: ..."`, and `"CSV export failed: ..."` have no severity level and render in the same bright cyan `(0.13, 0.83, 0.93)` as neutral status toasts.

### 3.5 Crosshair outlines are missing end caps on `Cross` / `CrossDot` styles
- **Severity:** Low
- **Affected code:** `src/ui/imgui_ui.cpp` (`draw_crosshair_and_hitmarker`, lines 234–243)
- **Details:** Outlines are drawn via `AddLine(a, b, outline_col, thick + 2 * outline)` using the same endpoints `a` and `b` as the inner stroke. Because `AddLine` uses flat butt caps without extending endpoints by `outline`, the tips of all four crosshair arms have no outline border.

### 3.6 `clang-format` violations across 11 C++ files (106 violations total)
- **Severity:** Medium (Code Style Non-Adherence)
- **Affected code:** Verified by running `python scripts/check_format.py` and `clang-format -style=file --dry-run --Werror`:
  - `include/core/app_config.hpp` — 1 violation (line 112: >100 column limit)
  - `src/app/application.cpp` — 7 violations (lines 829, 832, 956–957, 966–967, 1006)
  - `src/app/config_io.cpp` — 3 violations (lines 250–251)
  - `src/app/main.cpp` — 1 violation (line 20: `#include` sorting of `<windows.h>` / `<shellapi.h>` without `// clang-format off`)
  - `src/renderer/vulkan_renderer.cpp` — 4 violations (lines 1, 141, 322)
  - `src/scenarios/movement.cpp` — 10 violations (lines 357–358, 362, 566–567, 569–570)
  - `src/ui/imgui_ui.cpp` — 16 violations (lines 672–673, 763, 770–771, 773, 827, 847–848, 907–909, 1327–1328)
  - `tests/renderer/renderer_tests.cpp` — 1 violation (line 2: include order)
  - `tests/scenarios/scenario_tests.cpp` — 6 violations (lines 234–235, 278–279)
  - `libs/vkforge/src/vma_impl.cpp` — 1 violation (line 2: include order)
  - `libs/vkforge/src/vulkan_renderer.cpp` — 56 violations (lines 1, 336–337, 627–631, 648–652, 656, 1768–1800, etc.)

### 3.7 `scripts/check_format.py` omits `libs/vkforge/` from formatting verification
- **Severity:** Low (Code Style Tooling)
- **Affected code:** `scripts/check_format.py` (line 13)
- **Details:** `SEARCH_ROOTS = ("include", "src", "tests")` excludes `libs/vkforge/`, allowing 57 formatting violations in first-party `vkforge` sources to go undetected by `check_format.py`.

### 3.8 `.clang-tidy` identifier-naming rule violations in `include/math/vk_math.hpp`
- **Severity:** Low (Code Style Non-Adherence)
- **Affected code:** `.clang-tidy` (lines 27–58), `include/math/vk_math.hpp` (lines 89, 160, 267, 463, 568, 591, 600, 1442–1446, 1462)
- **Details:** `.clang-tidy` enforces `ConstexprVariablePrefix: k` / `ConstexprVariableCase: CamelCase` and `StructCase: CamelCase`, which are violated by:
  - `constexpr float a, b, c, d, e` in `aces_tonemap_approx` (lines 1442–1446) and `constexpr float inv` in `unpack_unorm8x4` (line 1462) — missing `k` prefix / `CamelCase`.
  - Lowercase structs `vec2`, `vec3`, `vec4`, `quat`, `mat3`, `mat3x4_std140`, `mat4` (likely intentional GLSL naming, but not exempted in `.clang-tidy`).

### 3.9 `README.md` documentation is out of sync with actual repository contents
- **Severity:** Low
- **Affected code:** `README.md` (lines 8, 10, 49–55)
- **Details:**
  - Claims *"5 Realistic Playable Arenas"* (there are **6**: `shooting_range`, `desert_courtyard`, `sky_colosseum`, `warehouse`, `cyber_lab`, `minimal`).
  - Claims *"14 Data-Driven Drills & 4 Playlists"* (there are **22 scenarios** and **5 playlists**).
  - CLI Flags table omits `--arena`, `--weapon`, and `--screenshot` (all supported by `src/app/main.cpp`).

### 3.10 Outdated / contradicting front-face convention comments in core headers
- **Severity:** Low
- **Affected code:** `include/math/vk_math.hpp` (line 42), `include/core/i_renderer.hpp` (line 103) vs. `libs/vkforge/src/vulkan_renderer.cpp` (lines 1478–1484)
- **Details:** Both `vk_math.hpp` and `i_renderer.hpp` state that pipelines rendering CCW meshes with Y-down Vulkan projection *"must use `VK_FRONT_FACE_CLOCKWISE`"*, directly contradicting the actual working renderer (`rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE`).

---

## 4. Vulkan Renderer, Shaders & 3D Asset Bugs

### 4.1 Missing Synchronization2 barrier between Pass 1 (3D scene) and Pass 2 (weapon viewmodel)
- **Severity:** Critical
- **Affected code:** `libs/vkforge/src/vulkan_renderer.cpp` (`render_frame`, lines 586–599; `begin_scene_rendering`, lines 1945–1981)
- **Details:** When `has_overlay_3d` is true (weapon viewmodel enabled), Pass 1 ends dynamic rendering after writing `msaa_color_` (or `swapchain_images_[img_idx]` at 1x MSAA) and `depth_image_`. Pass 2 immediately calls `vkCmdBeginRendering` with `LOAD_OP_LOAD` on the same color image and `LOAD_OP_CLEAR` on the same depth image with **zero `vkCmdPipelineBarrier2` execution/memory barrier** in between. This is a Vulkan RAW/WAW synchronization hazard (flagged by Vulkan Validation Layers' synchronization validation) and can cause flicker or corruption on GPUs that overlap rendering passes.

### 4.2 Permanent black/frozen window after minimize-and-restore if swapchain becomes null
- **Severity:** Critical
- **Affected code:** `libs/vkforge/src/vulkan_renderer.cpp` (`render_frame`, lines 511–515; `create_swapchain`, lines 1138–1140), `src/app/application.cpp` (`run`, lines 898–903)
- **Details:** If `VK_ERROR_OUT_OF_DATE_KHR` triggers `recreate_swapchain()` while minimizing (`caps.currentExtent == {0, 0}`), `destroy_swapchain()` destroys `swapchain_` and `create_swapchain()` returns early with `swapchain_ == VK_NULL_HANDLE`. When the user restores the window to its original resolution, `fb_extent == last_extent_`, so `application.cpp` does **not** call `renderer_->on_resize(fb_extent)`. On every subsequent frame, `render_frame()` hits `if (swapchain_ == VK_NULL_HANDLE) return Status::ok_status();` and permanently stops rendering until the user manually resizes the window.

### 4.3 Diverged duplicate shaders (`shaders/` vs `libs/vkforge/shaders/`) and stale `src/renderer/gpu_types.hpp`
- **Severity:** High
- **Affected code:** `shaders/pbr.vert`, `shaders/pbr.frag`, `libs/vkforge/shaders/pbr.vert`, `libs/vkforge/shaders/pbr.frag`, `scripts/compile_shaders.py`, `src/renderer/gpu_types.hpp`, `tests/renderer/renderer_tests.cpp`
- **Details:**
  - `CMakeLists.txt` compiles `libs/vkforge/shaders/pbr.{vert,frag}`, which read dynamic per-arena fog from `u_frame.ground_ambient_fog.w` and per-entity rim strength from `pc.custom_params.w`.
  - Root `shaders/pbr.frag` is out of sync (hardcoded `0.30` fog, hardcoded `0.72` rim strength, old UBO/push-constant names).
  - Running `python scripts/compile_shaders.py` defaults to `--src shaders --out build/shaders`, silently overwriting the compiled `vkforge` SPIR-V shaders with the stale root shaders and breaking per-arena fog and rim lighting.
  - `src/renderer/gpu_types.hpp` is an unused stale copy of `libs/vkforge/src/gpu_types.hpp`, and `tests/renderer/renderer_tests.cpp` validates the stale copy rather than the active `vkforge` structs.

### 4.4 `room_contact_ao()` erroneously darkens the weapon viewmodel and open-air `sky_colosseum`
- **Severity:** Medium
- **Affected code:** `libs/vkforge/shaders/pbr.frag` (`room_contact_ao`, lines 123–135; line 209), `src/renderer/vulkan_renderer.cpp` (line 314)
- **Details:** `room_contact_ao()` assumes an enclosed room of size `±12.6m × ±14.6m` starting at `y=0`, and runs on every draw call where `is_entity == false`:
  - Weapon viewmodels are submitted with `is_target = false` (`is_entity = false`), so the gun receives fake room-seam AO darkening whenever the camera is near `|x| > 10.5`, `|z| > 12.5`, or low `y`.
  - `arena_sky_colosseum.glb` spans `[-43.9, +45.8]` in X and `[-51.2, +32.1]` in Z (open air), so all distant marble/colosseum geometry beyond `12.6m/14.6m` is permanently darkened by `0.76x` ambient occlusion.

### 4.5 `ImGuiUi::on_swapchain_recreated()` ignores swapchain format and MSAA changes
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`on_swapchain_recreated`, lines 598–604), `libs/vkforge/src/vulkan_renderer.cpp` (`recreate_swapchain`, lines 1255–1265)
- **Details:** When `recreate_swapchain()` detects a new `swapchain_format_`, `vkforge` rebuilds its PBR pipeline for the new format, but `ImGuiUi::on_swapchain_recreated()` only calls `ImGui_ImplVulkan_SetMinImageCount()` and never updates `color_format_` or recreates the ImGui Vulkan pipeline — causing Vulkan Dynamic Rendering format-mismatch validation errors if the surface format changes (e.g. HDR/display switch).

### 4.6 `clear_color` is not color-space matched between UNORM and SRGB swapchains
- **Severity:** Low
- **Affected code:** `libs/vkforge/src/vulkan_renderer.cpp` (`begin_scene_rendering`, lines 1945–1950; `create_swapchain`, lines 1094–1113), `src/app/application.cpp` (`lighting_for_arena`, lines 281–371)
- **Details:** The fragment shader conditionally encodes linear->sRGB via `sky_ambient_encode_srgb.w`, so geometry renders consistently on UNORM vs. SRGB swapchains. However, `clear_color` (e.g., open-sky blue `{0.38, 0.62, 0.90}`) is passed raw to `VkClearValue`: on UNORM swapchains it displays as intended sRGB sky blue, while on SRGB-only fallback swapchains Vulkan applies hardware linear->sRGB encoding on clear, making the sky washed out (and ImGui UI also suffers double-gamma washout on SRGB fallback).

### 4.7 `gltf_loader.cpp` silently drops `doubleSided`, `occlusionTexture`, `alphaMode`, and `emissiveTexture`
- **Severity:** Medium
- **Affected code:** `src/assets/gltf_loader.cpp` (lines 697–724), `libs/vkforge/src/vulkan_renderer.cpp` (`create_pbr_pipeline`, line 1482)
- **Details:** All 13 `.glb` models in `assets/models/` specify `doubleSided: true` on their materials (including thin decorative geometry such as `DesertBanner` in `arena_desert_courtyard.glb`), and `viewmodel_rifle.glb` (`HK_416`) provides an `occlusionTexture`. `gltf_loader.cpp` ignores `doubleSided` and `occlusionTexture`, and `vkforge` unconditionally uses `VK_CULL_MODE_BACK_BIT`, culling backfaces of any single-plane double-sided meshes and losing baked rifle AO.

### 4.8 `vkforge` never recycles GPU resource handle slots and `Application` never frees unused uploaded assets
- **Severity:** Low
- **Affected code:** `libs/vkforge/src/vulkan_renderer.cpp` (`meshes_`, `textures_`, `materials_`, lines 289–445), `src/app/application.cpp` (`upload_model_asset`, `arena_cache_`, `custom_target_models_`)
- **Details:** `destroy_mesh`, `destroy_texture`, and `destroy_material` leave tombstones in vectors that grow monotonically; meanwhile `Application` caches every loaded arena and custom target model for the entire process lifetime and discards intermediate `TextureHandle` / `MaterialHandle` lists after `upload_model_asset()`, relying solely on `renderer_->shutdown()`.

### 4.9 `render_frame()` leaves `image_available` semaphore signaled on mid-frame errors
- **Severity:** Low
- **Affected code:** `libs/vkforge/src/vulkan_renderer.cpp` (`render_frame`, lines 530–682)
- **Details:** After `vkAcquireNextImageKHR` signals `fs.image_available`, if any command-recording or fence-reset error returns early before `vkQueueSubmit2`, `fs.image_available` remains signaled without being waited on.

### 4.10 `request_frame_capture()` edge cases (format assumptions & sticky retry)
- **Severity:** Low
- **Affected code:** `libs/vkforge/src/vulkan_renderer.cpp` (`render_frame`, lines 618–695; `write_bmp_from_swapchain`, lines 1630–1696)
- **Details:** If `swapchain_supports_transfer_src_` is false or `create_readback_buffer()` fails, `pending_capture_path_` is never cleared and no error is returned (causing endless retries on allocation failure). `write_bmp_from_swapchain()` also assumes 8-bit `B8G8R8A8`/`R8G8B8A8` formats and silently writes garbled pixels for 10-bit or float swapchains.

### 4.11 `ensure_arena_loaded()` checks `ArenaWallMat` for `cyber_lab`, which does not exist in `arena_cyber_lab.glb`
- **Severity:** Low
- **Affected code:** `src/app/application.cpp` (`ensure_arena_loaded`, lines 267–272), `assets/models/arena_cyber_lab.glb`
- **Details:** `arena_cyber_lab.glb` has `ArenaFloorMat` (gets procedural grid) but its walls use `CyberSlateWall` rather than `ArenaWallMat`, so the wall grid check never matches for `cyber_lab`.

---

## 5. App Lifecycle, Platform/Input, Config, Audio & Stats Bugs

### 5.1 `raw_mouse_input` setting is a non-functional placebo
- **Severity:** High
- **Affected code:** `include/core/app_config.hpp` (line 26), `src/ui/imgui_ui.cpp` (line 1540), `src/platform/platform_sdl3.cpp` (`apply_raw_mouse_hints`, lines 26–30), `src/app/application.cpp`
- **Details:** The Settings UI exposes `"Raw Mouse Input (Zero Acceleration)"` and persists `aim.raw_mouse_input` to `config.json`, but neither `Application` nor `PlatformSdl3` ever reads it (`PlatformSdl3` always hardcodes `SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE = "0"`).

### 5.2 Keyboard hotkeys use layout-dependent keycodes instead of physical scancodes
- **Severity:** High
- **Affected code:** `src/platform/platform_sdl3.cpp` (`poll_events`, lines 113–119), `src/platform/input_mapping.cpp` (`map_sdl_keycode`, lines 11–59)
- **Details:** `PlatformSdl3` maps `event.key.key` (logical keycode) instead of `event.key.scancode`. On non-Latin keyboard layouts (e.g., Arabic, Russian, Greek, Hebrew) or AZERTY, pressing physical `R`, `V`, or `W/A/S/D` produces non-matching keycodes, breaking reload (`R`), quick-restart (`R`), and weapon viewmodel toggle (`V`).

### 5.3 `Application` never checks `ui_->wants_keyboard_capture()` / `wants_mouse_capture()` for global hotkeys
- **Severity:** Medium
- **Affected code:** `src/app/application.cpp` (`run`, lines 912–964)
- **Details:** `IUi::wants_keyboard_capture()` and `wants_mouse_capture()` are never called anywhere. Pressing `F11` (or future hotkeys) triggers even while typing inside ImGui text inputs such as the Scenario Browser search bar or Settings numeric inputs.

### 5.4 `PlatformSdl3::is_focused()` can remain permanently stuck `true` after `focus_window()`
- **Severity:** Medium
- **Affected code:** `src/platform/platform_sdl3.cpp` (`is_focused`, lines 207–215; `focus_window`, lines 217–222)
- **Details:** `focus_window()` unconditionally sets `focused_ = true`, and `is_focused()` returns `focused_ || ((flags & SDL_WINDOW_INPUT_FOCUS) != 0)`. If `SDL_RaiseWindow()` is blocked by OS focus-stealing prevention (common on Windows), `SDL_WINDOW_INPUT_FOCUS` is never set and no `FOCUS_LOST` event is emitted, leaving `is_focused()` stuck `true` and trapping relative mouse mode without focus.

### 5.5 `PlatformSdl3::poll_events()` discards the return value of `event_hook_`
- **Severity:** Low
- **Affected code:** `src/platform/platform_sdl3.cpp` (line 95)
- **Details:** `RawPlatformEventHook` returns `bool`, yet `poll_events()` casts it to `(void)` and always forwards events to `input_tracker_` regardless of consumption.

### 5.6 HUD hint text lies about `R` keybinding on magazine scenarios
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_in_game_hud`, line 1312), `src/app/application.cpp` (`run`, lines 953–963)
- **Details:** On scenarios with `magazine_size > 0` (`desert_crouch_duels`, `desert_patrol_switch`, `tactical_peekers`), pressing `R` in-game reloads and does **not** restart the drill (`manual_reload_only == true`). However, `##HudHints` unconditionally displays `"ESC Pause  |  R Restart  |  V Weapon"`.

### 5.7 Pressing `R` to restart from `PauseOverlay` omits `focus_window()` and `suppress_next_fire_`
- **Severity:** Medium
- **Affected code:** `src/app/application.cpp` (`run`, lines 953–963 vs. `handle_ui_actions`, lines 570–578)
- **Details:** Clicking `"Restart Drill (R)"` calls `platform_->focus_window()` and sets `suppress_next_fire_ = true`, whereas pressing the `R` key on `PauseOverlay` skips both.

### 5.8 `PerfBadge` ignores `show_fps_overlay == false` whenever `show_frametime_graph == true`
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_in_game_hud`, lines 1274–1299)
- **Details:** If a user unchecks `"Show FPS Overlay"` and checks `"Show Frametime Graph"`, the `##PerfBadge` window renders the `"%.0f FPS | %.2f ms"` text unconditionally because there is no `if (show_fps)` guard around lines 1283–1286.

### 5.9 Dragging any Settings slider writes `user_data/config.json` to disk every frame + redundant `"Apply Settings"` button
- **Severity:** High
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_settings`, lines 1640–1646), `src/app/application.cpp` (`apply_updated_config`, line 547)
- **Details:** Every frame where a slider moves sets `changed = true`, emitting `UiAction::Type::UpdateConfig`, which immediately truncates and writes `user_data/config.json` (hundreds of disk writes/sec at uncapped FPS). Additionally, the `"Apply Settings"` button is redundant (all changes are already live) and gives no visual feedback.

### 5.10 Settings UI clamps, missing fields, and `max_fps = 1` UI freeze hazard
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_settings`, lines 1476–1635), `src/app/config_io.cpp` (lines 222–268)
- **Details:**
  - Setting `max_fps` to `1` (or `2`) via `InputInt` is permitted by both UI and `config_io.cpp` (which does not clamp `max_fps` at all, and allows negative JSON values to wrap to `uint32_t` ~4 billion!). Setting `max_fps = 1` causes `pace_frame()` to sleep ~1 second per frame, making the UI nearly unusable.
  - UI slider/clamp ranges disagree with `config_io.cpp` (`mouse_dpi`: `[100, 32000]` vs `[50, 64000]`; `cm_per_360`: `[5, 120]` vs `[1, 300]`; `fov_degrees`: `[60, 130]` vs `[20, 160]`; volumes: `[0, 1]` vs `[0, 2]`; crosshair dimensions all narrower in UI).
  - `crosshair.hitmarker_color`, `crosshair.kill_hitmarker_color`, `video.msaa_samples`, `video.width`, and `video.height` are persisted in `config.json` but cannot be configured in Settings (and `apply_updated_config()` does not handle MSAA or audio asset path updates).

### 5.11 Temporary CLI flags (`--arena`, `--weapon`) permanently overwrite `user_data/config.json` on exit and are unvalidated
- **Severity:** Medium
- **Affected code:** `src/app/application.cpp` (`initialize`, lines 92–103; `shutdown`, lines 1091–1093), `src/app/main.cpp` (lines 38–64)
- **Details:**
  - Launching with `--arena minimal --weapon pistol` mutates `config_` in memory; on normal exit (without `--smoke-test-frames`/`--screenshot`), `shutdown()` saves `config_` back to `user_data/config.json`, permanently overwriting the user's saved preferences.
  - `--arena <invalid>` and `--weapon <invalid>` are not validated, storing invalid strings into `config_.video.selected_arena` / `viewmodel_weapon`.
  - Unknown CLI flags or flags with missing arguments (`--scenario` at end of argv) are silently ignored.

### 5.12 `config.json` directory path overrides are parsed/saved but completely ignored at runtime
- **Severity:** Low
- **Affected code:** `include/core/app_config.hpp` (lines 133–137), `src/app/config_io.cpp` (lines 211–215), `src/app/application.cpp` (`initialize`)
- **Details:** `scenarios_dir`, `playlists_dir`, `assets_dir`, and `stats_dir` are read from and saved to `config.json`, yet `Application::initialize()` ignores them and exclusively uses hardcoded `RuntimePaths`. Also `save_app_config()` does not guard against non-finite floats (which serialize as `null` in JSON).

### 5.13 `PostRunSummary` falsely celebrates `"NEW PERSONAL BEST!"` on ties and 0-point runs
- **Severity:** Medium
- **Affected code:** `src/ui/imgui_ui.cpp` (`render_post_run_summary`, line 1418)
- **Details:** `is_new_pb = (agg.total_runs <= 1u) || (r.final_score >= agg.best_score - 1.0e-3);` evaluates to `true` whenever a run merely *ties* the existing PB (since the run was already recorded into `stats_store_` before `PostRunSummary` renders, `agg.best_score` already includes `r.final_score`!), including 0-point runs where the player never shot.

### 5.14 Hot-reload edge cases: duplicate-ID lockout & stale active playlist *(extends `problems.md` #2)*
- **Severity:** Medium
- **Affected code:** `src/scenarios/scenario_repository.cpp` (`poll_directory`, lines 1043–1125), `src/app/application.cpp` (`poll_hot_reload`, lines 663–695; `advance_playlist`, lines 500–524)
- **Details:**
  - As noted in `problems.md` #2, a file rejected for a duplicate ID records its `content_hash` and is never re-evaluated if the winning file is later deleted/renamed (also applies when an existing valid file is edited to a conflicting ID).
  - If the currently active playlist is edited or deleted via hot-reload, `Application::active_playlist_` is never refreshed or cancelled. If `advance_playlist()` tries to start a scenario that was deleted, `select_and_start_scenario()` only shows a toast and leaves the user stuck on `PostRunSummary` with `playlist_state_.active == true`.

### 5.15 `FrameTiming` clamps real frame hitches (>100 ms) in telemetry and frametime graph
- **Severity:** Low
- **Affected code:** `src/app/application.cpp` (`run`, lines 875–886)
- **Details:** `dt_s` is clamped to `0.1s` before computing `timing.frame_time_ms` and `timing.fps_instant`, hiding real >100 ms stalls (e.g., synchronous arena GLB loads) behind a capped `100.00 ms` / `10 FPS` readout.

### 5.16 `AudioEngine`: muting does not silence active voices, and `play_sound()` scales by `hit_volume`
- **Severity:** Low
- **Affected code:** `src/audio/audio_engine.cpp` (`apply_config`, line 334; `play_sound`, lines 404–413)
- **Details:**
  - `apply_config()` only copies `config_`; toggling `muted = true` or changing `master_volume` does not stop or attenuate already-playing voices (it never calls `ma_engine_set_volume()`).
  - `play_sound(SoundHandle, ...)` unconditionally multiplies gain by `config_.hit_volume` regardless of the sound's role.

### 5.17 `StatsStore::record_run()` accepts invalid/NaN/negative/inconsistent runs and silently loses them on reload *(from `problems.md` #3, still present)*
- **Severity:** High
- **Affected code:** `src/stats/stats_store.cpp` (`record_run`, lines 225–254; `run_to_json`, lines 64–82; `export_csv`, lines 318–350)
- **Details:** `record_run()` does not validate finiteness or domain invariants (`shots_hit <= shots_fired`, non-negative scores/durations/percentages, valid `cm_per_360`/`fov_degrees`) before appending to `runs.jsonl` and pushing into `runs_`. Non-finite floats serialize to `null` in JSON and are silently dropped as malformed lines on next launch, while `export_csv()` writes literal `nan`/`inf` strings.

### 5.18 `StatsStore` query ordering inconsistency & Tracking `accuracy_percent` display assumption
- **Severity:** Low
- **Affected code:** `src/stats/stats_store.cpp` (`query_runs`, lines 256–273; `query_recent_runs`, lines 275–282), `src/ui/imgui_ui.cpp` (lines 1700, 1746)
- **Details:** `query_runs()` returns results oldest-to-newest whereas `query_recent_runs()` returns newest-to-oldest (undocumented in `include/core/i_stats.hpp`). In `render_stats_history()`, the `"Acc / ToT"` chart and table always read `r.accuracy_percent` rather than `r.mode == ScenarioMode::Tracking ? r.time_on_target_percent : r.accuracy_percent`, and `Kills` / `Avg TTK` columns show `0` / `0 ms` for tracking runs.
