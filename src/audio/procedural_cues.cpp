#include "procedural_cues.hpp"

#include "core/i_audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace aim::audio_detail {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTailFadeSeconds = 0.002f;

struct Tone {
    float frequency_hz;
    float start_seconds;
    float duration_seconds;
    float amplitude;
    float decay_seconds;
    float attack_seconds;
};

PcmBuffer make_buffer(std::uint32_t sample_rate, float duration_seconds) {
    PcmBuffer buffer;
    buffer.sample_rate = sample_rate;
    buffer.channels = 1;
    const float frames_float = duration_seconds * static_cast<float>(sample_rate);
    const std::size_t frames =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(frames_float)));
    buffer.samples.assign(frames, 0.0f);
    return buffer;
}

void add_tone(PcmBuffer& buffer, const Tone& tone) {
    const float sample_rate = static_cast<float>(buffer.sample_rate);
    const std::size_t start =
        static_cast<std::size_t>(std::max<long>(0L, std::lround(tone.start_seconds * sample_rate)));
    const std::size_t count = static_cast<std::size_t>(
        std::max<long>(1L, std::lround(tone.duration_seconds * sample_rate)));
    const std::size_t end = std::min(buffer.samples.size(), start + count);
    const float fade_seconds = std::min(tone.duration_seconds, kTailFadeSeconds);

    for (std::size_t i = start; i < end; ++i) {
        const float t = static_cast<float>(i - start) / sample_rate;
        float envelope = 1.0f;
        if (tone.attack_seconds > 0.0f && t < tone.attack_seconds) {
            envelope *= t / tone.attack_seconds;
        }
        envelope *= std::exp(-t / std::max(tone.decay_seconds, 1.0e-4f));
        const float remaining = tone.duration_seconds - t;
        if (fade_seconds > 0.0f && remaining < fade_seconds) {
            envelope *= std::max(0.0f, remaining / fade_seconds);
        }
        const float phase = 2.0f * kPi * tone.frequency_hz * t;
        buffer.samples[i] += tone.amplitude * envelope * std::sin(phase);
    }
}

void finalize_buffer(PcmBuffer& buffer) {
    if (buffer.samples.empty()) {
        return;
    }
    const float sample_rate = static_cast<float>(buffer.sample_rate);
    const long fade_frames_long = std::max<long>(1L, std::lround(kTailFadeSeconds * sample_rate));
    const std::size_t fade_frames =
        std::min<std::size_t>(buffer.samples.size(), static_cast<std::size_t>(fade_frames_long));
    const std::size_t fade_start = buffer.samples.size() - fade_frames;
    for (std::size_t i = 0; i < fade_frames; ++i) {
        const float factor =
            static_cast<float>(fade_frames - 1 - i) / static_cast<float>(fade_frames);
        buffer.samples[fade_start + i] *= factor;
    }
    for (float& sample : buffer.samples) {
        if (!std::isfinite(sample)) {
            sample = 0.0f;
        } else {
            sample = std::clamp(sample, -1.0f, 1.0f);
        }
    }
}

} // namespace

PcmBuffer synthesize_cue(AudioCue cue, std::uint32_t sample_rate) {
    if (sample_rate == 0) {
        sample_rate = kDefaultSampleRate;
    }

    PcmBuffer buffer;
    buffer.sample_rate = sample_rate;
    buffer.channels = 1;

    switch (cue) {
    case AudioCue::Hit:
        buffer = make_buffer(sample_rate, 0.035f);
        add_tone(buffer, {1400.0f, 0.0f, 0.035f, 0.60f, 0.008f, 0.0005f});
        add_tone(buffer, {2800.0f, 0.0f, 0.035f, 0.16f, 0.005f, 0.0005f});
        break;
    case AudioCue::Kill:
        buffer = make_buffer(sample_rate, 0.090f);
        add_tone(buffer, {880.0f, 0.0f, 0.090f, 0.42f, 0.024f, 0.0008f});
        add_tone(buffer, {1760.0f, 0.0f, 0.090f, 0.30f, 0.018f, 0.0008f});
        break;
    case AudioCue::Miss:
        buffer = make_buffer(sample_rate, 0.040f);
        add_tone(buffer, {180.0f, 0.0f, 0.040f, 0.36f, 0.012f, 0.0010f});
        break;
    case AudioCue::TrackingTick:
        buffer = make_buffer(sample_rate, 0.018f);
        add_tone(buffer, {1800.0f, 0.0f, 0.018f, 0.28f, 0.0045f, 0.0003f});
        break;
    case AudioCue::CountdownTick:
        buffer = make_buffer(sample_rate, 0.085f);
        add_tone(buffer, {520.0f, 0.0f, 0.085f, 0.42f, 0.028f, 0.0010f});
        break;
    case AudioCue::CountdownGo:
        buffer = make_buffer(sample_rate, 0.180f);
        add_tone(buffer, {1040.0f, 0.0f, 0.180f, 0.46f, 0.060f, 0.0010f});
        break;
    case AudioCue::RunComplete:
        buffer = make_buffer(sample_rate, 0.200f);
        add_tone(buffer, {660.0f, 0.0f, 0.080f, 0.42f, 0.026f, 0.0008f});
        add_tone(buffer, {990.0f, 0.080f, 0.120f, 0.48f, 0.038f, 0.0008f});
        break;
    case AudioCue::UiClick:
        buffer = make_buffer(sample_rate, 0.012f);
        add_tone(buffer, {1200.0f, 0.0f, 0.012f, 0.20f, 0.0025f, 0.0003f});
        add_tone(buffer, {600.0f, 0.0f, 0.012f, 0.08f, 0.0020f, 0.0003f});
        break;
    case AudioCue::UiHover:
        buffer = make_buffer(sample_rate, 0.007f);
        add_tone(buffer, {900.0f, 0.0f, 0.007f, 0.12f, 0.0015f, 0.0002f});
        break;
    case AudioCue::Count:
    default:
        return buffer;
    }

    finalize_buffer(buffer);
    return buffer;
}

} // namespace aim::audio_detail
