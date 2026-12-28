#pragma once

#include "core/app_config.hpp"
#include "core/i_simulation.hpp"
#include "core/result.hpp"
#include "core/types.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

namespace aim {

enum class AudioCue : std::uint8_t {
    Hit = 0,
    Kill,
    Miss,
    TrackingTick,
    CountdownTick,
    CountdownGo,
    RunComplete,
    UiClick,
    UiHover,
    Count,
};

class IAudioEngine : public NonCopyable {
public:
    virtual ~IAudioEngine() = default;

    // Must synthesize built-in low-latency fallback tones so cues play even without WAV files.
    virtual Status initialize(const AudioConfig& config) = 0;
    virtual void shutdown() = 0;

    virtual void apply_config(const AudioConfig& config) = 0;
    virtual Result<SoundHandle> load_sound(const std::filesystem::path& path) = 0;
    virtual Status bind_cue(AudioCue cue, SoundHandle sound) = 0;

    virtual void play_cue(AudioCue cue, float gain_scale = 1.0f, float pitch_scale = 1.0f) = 0;
    virtual void play_sound(SoundHandle sound, float gain_scale = 1.0f,
                            float pitch_scale = 1.0f) = 0;

    virtual void handle_sim_events(std::span<const SimEvent> events) = 0;
};

std::unique_ptr<IAudioEngine> create_audio_engine();

} // namespace aim
