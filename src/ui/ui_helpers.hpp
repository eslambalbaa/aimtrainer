#pragma once

#include "core/app_config.hpp"
#include "core/content_catalog.hpp"
#include "core/i_scenario.hpp"
#include "math/vk_math.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aim::ui {

struct LineSegment2D {
    math::vec2 a{};
    math::vec2 b{};
};

struct SparklineSeries {
    std::vector<float> normalized_y;
    float min_value = 0.0f;
    float max_value = 0.0f;
};

inline std::string_view mode_label(ScenarioMode mode) noexcept {
    switch (mode) {
    case ScenarioMode::Clicking:
        return "Clicking";
    case ScenarioMode::Tracking:
        return "Tracking";
    case ScenarioMode::Switching:
        return "Switching";
    }
    return "Unknown";
}

inline std::string_view fov_mode_label(FovMode mode) noexcept {
    switch (mode) {
    case FovMode::Horizontal16x9:
        return "Horizontal (16:9)";
    case FovMode::Vertical:
        return "Vertical";
    case FovMode::HorizontalActual:
        return "Horizontal (Native)";
    }
    return "Horizontal (16:9)";
}

inline std::string_view present_mode_label(PresentMode mode) noexcept {
    switch (mode) {
    case PresentMode::Immediate:
        return "Immediate (Uncapped / Lowest Latency)";
    case PresentMode::Mailbox:
        return "Mailbox (Tear-Free Uncapped)";
    case PresentMode::Fifo:
        return "FIFO (VSync)";
    }
    return "Immediate";
}

using aim::window_mode_label;

inline bool contains_case_insensitive(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    const auto to_lower = [](char c) noexcept {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    };
    for (std::size_t i = 0; i <= haystack.size() - needle.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (to_lower(haystack[i + j]) != to_lower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

inline bool matches_scenario_filter(const ScenarioDefinition& scenario,
                                    std::string_view search_query,
                                    std::optional<ScenarioMode> mode_filter) noexcept {
    if (mode_filter.has_value() && scenario.mode != *mode_filter) {
        return false;
    }
    if (search_query.empty()) {
        return true;
    }
    if (contains_case_insensitive(scenario.name, search_query) ||
        contains_case_insensitive(scenario.id, search_query) ||
        contains_case_insensitive(scenario.description, search_query)) {
        return true;
    }
    for (const std::string& tag : scenario.tags) {
        if (contains_case_insensitive(tag, search_query)) {
            return true;
        }
    }
    return false;
}

inline std::vector<LineSegment2D> compute_crosshair_segments(const math::vec2& center,
                                                             const CrosshairConfig& cfg) {
    std::vector<LineSegment2D> segments;
    if (cfg.style != CrosshairStyle::Cross && cfg.style != CrosshairStyle::CrossDot) {
        return segments;
    }

    const float gap = std::max(0.0f, cfg.gap_px);
    const float len = std::max(1.0f, cfg.size_px);
    segments.reserve(4);
    segments.push_back({{center.x - gap - len, center.y}, {center.x - gap, center.y}});
    segments.push_back({{center.x + gap, center.y}, {center.x + gap + len, center.y}});
    segments.push_back({{center.x, center.y - gap - len}, {center.x, center.y - gap}});
    segments.push_back({{center.x, center.y + gap}, {center.x, center.y + gap + len}});
    return segments;
}

inline std::array<LineSegment2D, 4> compute_hitmarker_segments(const math::vec2& center,
                                                               float inner_px = 4.0f,
                                                               float outer_px = 11.0f) noexcept {
    const float lo = std::max(1.0f, inner_px);
    const float hi = std::max(lo + 1.0f, outer_px);
    return {{
        {{center.x - hi, center.y - hi}, {center.x - lo, center.y - lo}},
        {{center.x + lo, center.y - lo}, {center.x + hi, center.y - hi}},
        {{center.x - hi, center.y + hi}, {center.x - lo, center.y + lo}},
        {{center.x + lo, center.y + lo}, {center.x + hi, center.y + hi}},
    }};
}

inline SparklineSeries normalize_sparkline(std::span<const float> values) {
    SparklineSeries series;
    if (values.empty()) {
        return series;
    }
    bool have_finite = false;
    float min_v = 0.0f;
    float max_v = 0.0f;
    for (float v : values) {
        if (!std::isfinite(v)) {
            continue;
        }
        if (!have_finite) {
            min_v = v;
            max_v = v;
            have_finite = true;
        } else {
            min_v = std::min(min_v, v);
            max_v = std::max(max_v, v);
        }
    }
    if (!have_finite) {
        series.normalized_y.assign(values.size(), 0.5f);
        return series;
    }
    series.min_value = min_v;
    series.max_value = max_v;
    series.normalized_y.reserve(values.size());

    const float range = series.max_value - series.min_value;
    if (range <= math::kEpsilon) {
        series.normalized_y.assign(values.size(), 0.5f);
        return series;
    }
    for (float v : values) {
        const float safe_v = std::isfinite(v) ? v : series.min_value;
        series.normalized_y.push_back(math::saturate((safe_v - series.min_value) / range));
    }
    return series;
}

inline float degrees_per_mouse_count(float cm_per_360, float mouse_dpi) noexcept {
    return math::degrees(radians_per_mouse_count(cm_per_360, mouse_dpi));
}

inline std::string format_timer_mmss(float seconds) {
    // Clamp upper bound before casting to int tenths to avoid signed integer overflow.
    const float clamped = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, 359999.9f) : 0.0f;
    const auto total_tenths = static_cast<int>(std::floor(clamped * 10.0f + 0.0001f));
    const int mins = total_tenths / 600;
    const int secs = (total_tenths / 10) % 60;
    const int tenths = total_tenths % 10;
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%02d:%02d.%d", mins, secs, tenths);
    return std::string(buf);
}

class FrameTimeHistory {
public:
    static constexpr std::size_t kCapacity = 180;

    void push(float frame_time_ms) noexcept {
        if (frame_time_ms <= 0.0f || !std::isfinite(frame_time_ms)) {
            return;
        }
        samples_[write_index_] = frame_time_ms;
        write_index_ = (write_index_ + 1) % kCapacity;
        if (count_ < kCapacity) {
            ++count_;
        }
    }

    [[nodiscard]] std::size_t count() const noexcept { return count_; }

    [[nodiscard]] float average_ms() const noexcept {
        if (count_ == 0) {
            return 0.0f;
        }
        float sum = 0.0f;
        for (std::size_t i = 0; i < count_; ++i) {
            sum += samples_[i];
        }
        return sum / static_cast<float>(count_);
    }

    [[nodiscard]] std::vector<float> ordered_samples() const {
        std::vector<float> out;
        out.reserve(count_);
        if (count_ < kCapacity) {
            for (std::size_t i = 0; i < count_; ++i) {
                out.push_back(samples_[i]);
            }
        } else {
            for (std::size_t i = 0; i < kCapacity; ++i) {
                out.push_back(samples_[(write_index_ + i) % kCapacity]);
            }
        }
        return out;
    }

private:
    std::array<float, kCapacity> samples_{};
    std::size_t write_index_ = 0;
    std::size_t count_ = 0;
};

} // namespace aim::ui
