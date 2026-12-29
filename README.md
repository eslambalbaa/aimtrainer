# aimtrainer

Cross-platform, high-performance 3D FPS Aim Trainer built with **C++20** and **Vulkan 1.3+**.

## Features

- **Standalone Shippable Vulkan 1.3+ Library (`libs/vkforge`):** Window-system-agnostic, drop-in C++20 PBR renderer using Dynamic Rendering (`vkCmdBeginRendering`), `synchronization2`, `volk`, VMA, Infinite Reverse-Z depth, hardware mipmap generation + 16x anisotropic filtering, MSAA, two-pass viewmodel projection, GPU timestamp queries, and uncapped low-latency presentation (`Immediate` / `Mailbox` / `FIFO`). See [libs/vkforge/README.md](libs/vkforge/README.md) to drop it directly into any C++20 project.
- **6 Realistic Playable Arenas & Realistic Models:** Tactical Shooting Range, Sunlit Desert Courtyard, Open-Air Sky Colosseum, Industrial Killhouse Warehouse, Cyber Esports Lab, and Classic Minimal Pro Grid — paired with a realistic tactical soldier model (`target_bot.glb`) and animated first-person weapon viewmodels (`HK 416 Rifle` and `TTI Pit Viper Pistol`, toggleable anytime with `V`, in Pause, or in Settings).
- **Deterministic FPS Aim Mechanics:** Raw unaccelerated mouse input via SDL3, exact `cm/360` + DPI + horizontal/vertical FOV conversion, and analytical ray-sphere, ray-capsule, and ray-mesh hit detection backed by a custom SIMD-accelerated (AVX2/SSE/NEON with scalar fallback) math library.
- **22 Data-Driven Drills & 5 Playlists:** Hot-reloadable JSON drills (`scenarios/*.json`) and playlists (`playlists/*.json`) validated against JSON Schemas (`scenarios/schema/`), covering `clicking`, `tracking`, and `switching` modes plus an extensible `IMovementRegistry` (`static`, `strafe`, `bounce`, `sine_orbit`, `crouch_strafe`, `jiggle_peek`, `popcorn`, `spiral_glide`).
- **Audio, Stats, UI & Native Windows Launch:** Low-latency `miniaudio` cue playback with procedural fallback cues, append-only JSONL run history with CSV export, Dear ImGui interface with live telemetry & progression sparklines, and a native `WIN32` GUI subsystem executable on Windows (no console/PowerShell popup on launch).
- **Self-Contained Dependencies:** All third-party dependencies (`SDL3`, `Vulkan-Headers`, `volk`, `VMA`, `nlohmann/json`, `miniaudio`, `tinygltf`, `Dear ImGui`, `doctest`, and optional `glslang`) are fetched locally into the CMake build directory with zero global system modifications.

## Prerequisites

- **C++20 compiler:** Clang 17+ (recommended on Windows via MSYS2 UCRT64), GCC 12+, or MSVC 19.34+
- **Build tools:** CMake 3.24+, Ninja
- **Runtime:** Vulkan 1.3+ capable GPU and driver (MoltenVK supported on macOS)
- **Optional:** Python 3.10+ and `clang-format` for validation and formatting checks; `glslc` or `glslangValidator` (or pass `-DAIMTRAINER_FETCH_GLSLANG=ON` to build `glslang` locally)

## Configure & Build

```bash
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_C_COMPILER=clang \
  -DAIMTRAINER_WARNINGS_AS_ERRORS=ON \
  -DAIMTRAINER_FETCH_GLSLANG=ON

cmake --build build
```

For a Release build, replace `-DCMAKE_BUILD_TYPE=Debug` with `-DCMAKE_BUILD_TYPE=Release`.

## Running

From the repository root:

```bash
# Launch into the training dashboard (Windows)
.\build\src\app\aimtrainer.exe

# Launch directly into a scenario
.\build\src\app\aimtrainer.exe --scenario gridshot

# Run a bounded frame smoke test and exit cleanly
.\build\src\app\aimtrainer.exe --scenario smooth_tracking --smoke-test-frames 15
```

### CLI Flags

| Flag | Description |
| :--- | :--- |
| `--scenario <id>` | Start directly into the specified scenario ID (e.g., `gridshot`, `microflick`, `fast_strafes`, `smooth_tracking`, `target_switch`). |
| `--arena <id>` | Temporarily override the active arena map (`auto`, `shooting_range`, `desert_courtyard`, `sky_colosseum`, `warehouse`, `cyber_lab`, `minimal`). |
| `--weapon <id>` | Temporarily override the weapon viewmodel (`rifle`, `pistol`, `minimal`, `none`). |
| `--smoke-test-frames <N>` | Render `N` frames and exit cleanly with status `0` (useful for automated runtime verification). |
| `--screenshot <path.bmp>` | Capture a rendered frame to a 24-bit BMP image. |
| `--help`, `-h` | Print command-line usage and exit. |

## Testing & Validation

```bash
# Run all C++ unit and integration test suites
ctest --test-dir build --output-on-failure

# Validate all scenario and playlist JSON files against their schemas
python scripts/validate_scenarios.py

# Verify clang-format compliance across include/, src/, and tests/
python scripts/check_format.py
```

## Directory Layout

```text
aimtrainer/
├── include/
│   ├── core/          # Decoupled C++20 subsystem interfaces (zero OS/third-party headers)
│   └── math/          # SIMD-accelerated Vulkan-native math library (vk_math.hpp)
├── src/
│   ├── platform/      # SDL3 windowing, raw mouse input, Vulkan surface creation
│   ├── renderer/      # Vulkan 1.3 Dynamic Rendering PBR renderer & VMA resource wrappers
│   ├── simulation/    # Deterministic aim loop, raycast hit detection, scoring & metrics
│   ├── scenarios/     # JSON scenario/playlist loader, schema validation, hot-reload, movement
│   ├── assets/        # glTF 2.0 / GLB loader & procedural mesh generators
│   ├── audio/         # miniaudio voice-pooled SFX engine & procedural fallback cues
│   ├── stats/         # JSONL run persistence, scenario aggregates, CSV export
│   ├── ui/            # Dear ImGui interface (intent-only UiAction separation)
│   └── app/           # Application entrypoint, subsystem wiring, config persistence
├── shaders/           # GLSL 460 vertex and PBR fragment shaders
├── assets/            # .glb 3D models, .wav audio cues, and OFL fonts
├── scenarios/         # Built-in JSON drills and JSON schemas (scenarios/schema/)
├── playlists/         # Built-in JSON playlists
├── scripts/           # Shader compilation, JSON validation, audio generation, formatting
├── tests/             # Unit and integration tests (doctest)
└── third_party/       # Local FetchContent dependency declarations
```
