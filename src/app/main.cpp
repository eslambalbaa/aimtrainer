#include "application.hpp"
#include "resource_locator.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

int main(int argc, char** argv) {
    try {
        aim::app::LaunchOptions options;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            if (arg == "--smoke-test-frames" && (i + 1) < argc) {
                const char* raw = argv[++i];
                if (raw != nullptr && raw[0] != '-') {
                    char* end_ptr = nullptr;
                    const unsigned long long parsed = std::strtoull(raw, &end_ptr, 10);
                    if (end_ptr != raw && *end_ptr == '\0') {
                        options.smoke_test_frames = static_cast<std::uint64_t>(parsed);
                    }
                }
            } else if (arg == "--scenario" && (i + 1) < argc) {
                options.initial_scenario_id = argv[++i];
            } else if (arg == "--help" || arg == "-h") {
                std::cout << "Usage: aimtrainer [--scenario <id>] [--smoke-test-frames <N>]\n";
                return 0;
            }
        }

        const aim::app::RuntimePaths paths = aim::app::resolve_runtime_paths(
            argc > 0 ? argv[0] : nullptr, std::filesystem::path(AIMTRAINER_DEFAULT_PROJECT_ROOT),
            std::filesystem::path(AIMTRAINER_DEFAULT_SHADER_DIR));

        aim::app::Application app;
        if (aim::Status st = app.initialize(paths, options); !st.ok()) {
            std::cerr << "[fatal] Startup failed: " << st.message() << "\n";
            return 1;
        }

        const int exit_code = app.run();
        app.shutdown();
        return exit_code;
    } catch (const std::exception& ex) {
        std::cerr << "[fatal] Unhandled exception: " << ex.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "[fatal] Unhandled unknown exception\n";
        return 1;
    }
}
