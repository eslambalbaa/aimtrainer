#pragma once

#include "core/i_audio.hpp"

#include <cstdint>
#include <vector>

namespace aim::audio_detail {

constexpr std::uint32_t kDefaultSampleRate = 48000;

struct PcmBuffer {
    std::uint32_t sample_rate = kDefaultSampleRate;
    std::uint32_t channels = 1;
    std::vector<float> samples;
};

PcmBuffer synthesize_cue(AudioCue cue, std::uint32_t sample_rate = kDefaultSampleRate);

} // namespace aim::audio_detail
