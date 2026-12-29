#include "application.hpp"
#include "resource_locator.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdio>
// windows.h must precede shellapi.h on MinGW/Windows SDK headers.
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

void report_fatal(const std::string& msg) {
    std::cerr << "[fatal] " << msg << "\n";
#ifdef _WIN32
    if (GetConsoleWindow() == nullptr) {
        MessageBoxA(nullptr, msg.c_str(), "aimtrainer - Fatal Error", MB_OK | MB_ICONERROR);
    }
#endif
}

int run_aimtrainer(int argc, char** argv) {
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
            } else if (arg == "--arena" && (i + 1) < argc) {
                options.initial_arena = argv[++i];
            } else if (arg == "--weapon" && (i + 1) < argc) {
                options.initial_weapon = argv[++i];
            } else if (arg == "--screenshot" && (i + 1) < argc) {
                options.screenshot_path = argv[++i];
            } else if (arg == "--help" || arg == "-h") {
                std::cout << "Usage: aimtrainer [--scenario <id>] [--arena <id>] "
                             "[--weapon <rifle|pistol|minimal|none>] "
                             "[--smoke-test-frames <N>] [--screenshot <path.bmp>]\n";
                return 0;
            }
        }

        const aim::app::RuntimePaths paths = aim::app::resolve_runtime_paths(
            argc > 0 ? argv[0] : nullptr, std::filesystem::path(AIMTRAINER_DEFAULT_PROJECT_ROOT),
            std::filesystem::path(AIMTRAINER_DEFAULT_SHADER_DIR));

        aim::app::Application app;
        if (aim::Status st = app.initialize(paths, options); !st.ok()) {
            report_fatal("Startup failed: " + st.message());
            return 1;
        }

        const int exit_code = app.run();
        app.shutdown();
        return exit_code;
    } catch (const std::exception& ex) {
        report_fatal(std::string("Unhandled exception: ") + ex.what());
        return 1;
    } catch (...) {
        report_fatal("Unhandled unknown exception");
        return 1;
    }
}

} // namespace

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    int wide_argc = 0;
    LPWSTR* wide_argv = CommandLineToArgvW(GetCommandLineW(), &wide_argc);

    std::vector<std::string> utf8_args;
    std::vector<char*> argv_ptrs;
    if (wide_argv != nullptr && wide_argc > 0) {
        utf8_args.reserve(static_cast<std::size_t>(wide_argc));
        for (int i = 0; i < wide_argc; ++i) {
            const int needed =
                WideCharToMultiByte(CP_UTF8, 0, wide_argv[i], -1, nullptr, 0, nullptr, nullptr);
            if (needed > 1) {
                std::string s(static_cast<std::size_t>(needed - 1), '\0');
                WideCharToMultiByte(CP_UTF8, 0, wide_argv[i], -1, s.data(), needed, nullptr,
                                    nullptr);
                utf8_args.push_back(std::move(s));
            } else {
                utf8_args.emplace_back();
            }
        }
        LocalFree(wide_argv);
    }
    if (utf8_args.empty()) {
        utf8_args.emplace_back("aimtrainer.exe");
    }
    argv_ptrs.reserve(utf8_args.size());
    for (std::string& s : utf8_args) {
        argv_ptrs.push_back(s.data());
    }

    // If explicitly invoked with CLI arguments from an existing parent terminal,
    // attach to that parent console without ever spawning a new window.
    if (utf8_args.size() > 1 && AttachConsole(ATTACH_PARENT_PROCESS) != 0) {
        FILE* dummy_out = nullptr;
        FILE* dummy_err = nullptr;
        (void)freopen_s(&dummy_out, "CONOUT$", "w", stdout);
        (void)freopen_s(&dummy_err, "CONOUT$", "w", stderr);
    }

    return run_aimtrainer(static_cast<int>(argv_ptrs.size()), argv_ptrs.data());
}
#else
int main(int argc, char** argv) {
    return run_aimtrainer(argc, argv);
}
#endif
