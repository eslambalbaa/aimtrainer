#pragma once

#include <filesystem>
#include <string>
#include <system_error>

namespace aim::app {

struct RuntimePaths {
    std::filesystem::path workspace_root;
    std::filesystem::path shader_dir;
    std::filesystem::path assets_dir;
    std::filesystem::path scenarios_dir;
    std::filesystem::path playlists_dir;
    std::filesystem::path user_data_dir;
    std::filesystem::path stats_dir;
    std::filesystem::path config_path;
};

inline bool is_workspace_root(const std::filesystem::path& dir) noexcept {
    std::error_code ec;
    return std::filesystem::is_directory(dir / "scenarios", ec) &&
           std::filesystem::is_directory(dir / "assets", ec) &&
           std::filesystem::is_directory(dir / "playlists", ec);
}

inline bool has_compiled_shaders(const std::filesystem::path& dir) noexcept {
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / "pbr.vert.spv", ec) &&
           std::filesystem::is_regular_file(dir / "pbr.frag.spv", ec);
}

inline RuntimePaths resolve_runtime_paths(const char* argv0,
                                          const std::filesystem::path& fallback_root,
                                          const std::filesystem::path& fallback_shaders) {
    RuntimePaths paths;
    std::error_code ec;

    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    std::filesystem::path exe_dir;
    if (argv0 != nullptr && argv0[0] != '\0') {
        exe_dir = std::filesystem::weakly_canonical(std::filesystem::path(argv0), ec).parent_path();
    }

    // Prefer the executable's own directory first so standalone bundles work regardless of CWD.
    if (!exe_dir.empty() && is_workspace_root(exe_dir)) {
        paths.workspace_root = exe_dir;
    } else if (!cwd.empty() && is_workspace_root(cwd)) {
        paths.workspace_root = cwd;
    } else if (!exe_dir.empty()) {
        std::filesystem::path probe = exe_dir;
        for (int depth = 0; depth < 6 && !probe.empty(); ++depth) {
            if (is_workspace_root(probe)) {
                paths.workspace_root = probe;
                break;
            }
            if (probe == probe.parent_path()) {
                break;
            }
            probe = probe.parent_path();
        }
    }

    if (paths.workspace_root.empty()) {
        paths.workspace_root = fallback_root;
    }

    if (!exe_dir.empty() && has_compiled_shaders(exe_dir / "shaders")) {
        paths.shader_dir = exe_dir / "shaders";
    } else if (!cwd.empty() && has_compiled_shaders(cwd / "shaders")) {
        paths.shader_dir = cwd / "shaders";
    } else if (has_compiled_shaders(fallback_shaders)) {
        paths.shader_dir = fallback_shaders;
    } else {
        paths.shader_dir = fallback_shaders;
    }

    paths.assets_dir = paths.workspace_root / "assets";
    paths.scenarios_dir = paths.workspace_root / "scenarios";
    paths.playlists_dir = paths.workspace_root / "playlists";
    paths.user_data_dir = paths.workspace_root / "user_data";
    paths.stats_dir = paths.user_data_dir / "stats";
    paths.config_path = paths.user_data_dir / "config.json";
    return paths;
}

} // namespace aim::app
