#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "core/i_audio.hpp"

#include "procedural_cues.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <vector>

namespace {

constexpr std::size_t kCueCount = static_cast<std::size_t>(aim::AudioCue::Count);
constexpr float kPi = 3.14159265358979323846f;

void append_u16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xFFu));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8u) & 0xFFu));
}

void append_u32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xFFu));
    bytes.push_back(static_cast<std::uint8_t>((value >> 8u) & 0xFFu));
    bytes.push_back(static_cast<std::uint8_t>((value >> 16u) & 0xFFu));
    bytes.push_back(static_cast<std::uint8_t>((value >> 24u) & 0xFFu));
}

void append_tag(std::vector<std::uint8_t>& bytes, const char* tag) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes.push_back(static_cast<std::uint8_t>(tag[i]));
    }
}

bool write_test_wav(const std::filesystem::path& path) {
    constexpr std::uint32_t kSampleRate = 48000;
    constexpr std::uint32_t kFrames = 4800;
    constexpr std::uint16_t kChannels = 1;
    constexpr std::uint16_t kBitsPerSample = 16;
    constexpr std::uint32_t kDataBytes = kFrames * 2;

    std::vector<std::uint8_t> bytes;
    bytes.reserve(44 + kDataBytes);
    append_tag(bytes, "RIFF");
    append_u32(bytes, 36 + kDataBytes);
    append_tag(bytes, "WAVE");
    append_tag(bytes, "fmt ");
    append_u32(bytes, 16);
    append_u16(bytes, 1);
    append_u16(bytes, kChannels);
    append_u32(bytes, kSampleRate);
    append_u32(bytes, kSampleRate * 2);
    append_u16(bytes, 2);
    append_u16(bytes, kBitsPerSample);
    append_tag(bytes, "data");
    append_u32(bytes, kDataBytes);
    for (std::uint32_t i = 0; i < kFrames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float value = 0.4f * std::sin(2.0f * kPi * 440.0f * t);
        const auto sample = static_cast<std::int16_t>(value * 32767.0f);
        append_u16(bytes, static_cast<std::uint16_t>(sample));
    }

    std::ofstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    return file.good();
}

aim::SimEvent make_event(aim::SimEvent::Type type, std::uint32_t target_value) {
    aim::SimEvent event;
    event.type = type;
    event.target_id.value = target_value;
    return event;
}

} // namespace

TEST_CASE("procedural cues synthesize finite bounded click-free PCM") {
    for (std::size_t i = 0; i < kCueCount; ++i) {
        const auto cue = static_cast<aim::AudioCue>(i);
        CAPTURE(static_cast<std::uint32_t>(cue));

        const aim::audio_detail::PcmBuffer pcm = aim::audio_detail::synthesize_cue(cue, 48000);
        CHECK(pcm.sample_rate == 48000);
        CHECK(pcm.channels == 1);
        REQUIRE(pcm.samples.size() >= 100);

        float peak = 0.0f;
        bool all_finite = true;
        bool all_bounded = true;
        for (const float sample : pcm.samples) {
            all_finite = all_finite && std::isfinite(sample);
            all_bounded = all_bounded && std::fabs(sample) <= 1.0f;
            peak = std::max(peak, std::fabs(sample));
        }
        CHECK(all_finite);
        CHECK(all_bounded);
        CHECK(peak > 0.02f);
        CHECK(std::fabs(pcm.samples.front()) <= 0.01f);
        CHECK(std::fabs(pcm.samples.back()) <= 1.0e-5f);

        const std::size_t tail_size = std::min<std::size_t>(pcm.samples.size(), 8);
        float tail_peak = 0.0f;
        for (std::size_t k = pcm.samples.size() - tail_size; k < pcm.samples.size(); ++k) {
            tail_peak = std::max(tail_peak, std::fabs(pcm.samples[k]));
        }
        CHECK(tail_peak <= peak * 0.2f);

        const aim::audio_detail::PcmBuffer repeat = aim::audio_detail::synthesize_cue(cue, 48000);
        CHECK(repeat.samples == pcm.samples);
    }
}

TEST_CASE("audio engine initializes, routes cues and sim events headlessly") {
    std::unique_ptr<aim::IAudioEngine> engine = aim::create_audio_engine();
    REQUIRE(engine != nullptr);

    engine->shutdown();
    engine->play_cue(aim::AudioCue::Hit);
    engine->shutdown();

    aim::AudioConfig config;
    REQUIRE(engine->initialize(config).ok());

    for (std::size_t i = 0; i < kCueCount; ++i) {
        engine->play_cue(static_cast<aim::AudioCue>(i), 0.8f, 1.1f);
    }
    engine->play_cue(static_cast<aim::AudioCue>(200), 1.0f, 1.0f);

    for (int i = 0; i < 64; ++i) {
        engine->play_cue(aim::AudioCue::Hit, 1.0f, 1.0f);
        engine->play_cue(aim::AudioCue::TrackingTick, 0.5f, 1.0f);
    }

    std::vector<aim::SimEvent> events;
    events.push_back(make_event(aim::SimEvent::Type::CountdownTick, 0));
    events.push_back(make_event(aim::SimEvent::Type::RunStarted, 0));
    events.push_back(make_event(aim::SimEvent::Type::ShotFired, 0));
    events.push_back(make_event(aim::SimEvent::Type::TargetHit, 5));
    events.push_back(make_event(aim::SimEvent::Type::TargetKilled, 5));
    events.push_back(make_event(aim::SimEvent::Type::TargetHit, 6));
    events.push_back(make_event(aim::SimEvent::Type::TargetKilled, 7));
    events.push_back(make_event(aim::SimEvent::Type::ShotMissed, 0));
    events.push_back(make_event(aim::SimEvent::Type::TrackingTickHit, 0));
    events.push_back(make_event(aim::SimEvent::Type::TrackingTickMiss, 0));
    events.push_back(make_event(aim::SimEvent::Type::RunCompleted, 0));
    engine->handle_sim_events(events);

    config.muted = true;
    engine->apply_config(config);
    engine->play_cue(aim::AudioCue::Hit);
    engine->handle_sim_events(events);

    config.muted = false;
    config.master_volume = 0.5f;
    config.hit_volume = 0.25f;
    config.kill_volume = 0.75f;
    config.miss_volume = 0.1f;
    config.ui_volume = 0.3f;
    engine->apply_config(config);
    engine->play_cue(aim::AudioCue::Kill, 1.5f, 0.9f);
    engine->play_cue(aim::AudioCue::UiClick, 0.5f, 1.2f);

    engine->shutdown();
    engine->shutdown();

    REQUIRE(engine->initialize(aim::AudioConfig{}).ok());
    engine->play_cue(aim::AudioCue::RunComplete);
    engine->shutdown();
}

TEST_CASE("audio engine reports missing files and loads decodable wav files") {
    std::unique_ptr<aim::IAudioEngine> engine = aim::create_audio_engine();
    REQUIRE(engine != nullptr);

    const std::filesystem::path base =
        std::filesystem::path(AIMTRAINER_BINARY_DIR) / "audio_test_tmp";
    std::error_code directory_error;
    std::filesystem::create_directories(base, directory_error);
    REQUIRE_FALSE(directory_error);

    const std::filesystem::path missing_path = base / "definitely_missing_sound.wav";
    std::error_code remove_error;
    std::filesystem::remove(missing_path, remove_error);

    REQUIRE(engine->initialize(aim::AudioConfig{}).ok());

    const auto missing = engine->load_sound(missing_path);
    REQUIRE_FALSE(missing.ok());
    CHECK(missing.error().code == aim::ErrorCode::NotFound);

    const auto invalid_bind = engine->bind_cue(aim::AudioCue::Hit, aim::SoundHandle{9999});
    REQUIRE_FALSE(invalid_bind.ok());
    const auto invalid_cue_bind = engine->bind_cue(aim::AudioCue::Count, aim::SoundHandle{});
    REQUIRE_FALSE(invalid_cue_bind.ok());

    const std::filesystem::path wav_path = base / "tone_440hz.wav";
    const bool wrote_wav = write_test_wav(wav_path);
    REQUIRE(wrote_wav);

    const auto loaded = engine->load_sound(wav_path);
    CHECK(loaded.ok());
    if (loaded.ok()) {
        CHECK(loaded.value().valid());
        CHECK(engine->bind_cue(aim::AudioCue::Hit, loaded.value()).ok());
        engine->play_cue(aim::AudioCue::Hit, 1.0f, 1.0f);
        engine->play_sound(loaded.value(), 0.5f, 1.25f);
    }

    engine->shutdown();
    std::filesystem::remove(wav_path, remove_error);
    std::filesystem::remove(base, remove_error);
}
