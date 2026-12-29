#include "core/i_audio.hpp"

#include "miniaudio.h"
#include "procedural_cues.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace aim {
namespace {

constexpr std::uint32_t kDefaultSampleRate = 48000;
constexpr std::uint32_t kDefaultChannels = 2;
constexpr std::uint32_t kDefaultPeriodMs = 10;
constexpr std::size_t kVoicesPerClip = 16;
constexpr std::size_t kCueCount = static_cast<std::size_t>(AudioCue::Count);

std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string utf8 = path.generic_u8string();
    if (utf8.empty()) {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
}

float sanitized_volume(float volume) {
    if (!std::isfinite(volume) || volume <= 0.0f) {
        return 0.0f;
    }
    return volume;
}

float sanitized_pitch(float pitch) {
    if (!std::isfinite(pitch) || pitch <= 0.0f) {
        return 1.0f;
    }
    return pitch;
}

float cue_category_volume(const AudioConfig& config, AudioCue cue) {
    switch (cue) {
    case AudioCue::Hit:
    case AudioCue::TrackingTick:
        return sanitized_volume(config.hit_volume);
    case AudioCue::Kill:
        return sanitized_volume(config.kill_volume);
    case AudioCue::Miss:
        return sanitized_volume(config.miss_volume);
    case AudioCue::CountdownTick:
    case AudioCue::CountdownGo:
    case AudioCue::RunComplete:
    case AudioCue::UiClick:
    case AudioCue::UiHover:
        return sanitized_volume(config.ui_volume);
    case AudioCue::Count:
    default:
        return sanitized_volume(config.hit_volume);
    }
}

class EngineHolder {
public:
    EngineHolder() = default;
    EngineHolder(const EngineHolder&) = delete;
    EngineHolder& operator=(const EngineHolder&) = delete;

    ~EngineHolder() { reset(); }

    bool init(bool use_device, std::uint32_t sample_rate, std::uint32_t channels,
              std::uint32_t period_ms) {
        reset();
        ma_engine_config config = ma_engine_config_init();
        config.channels = channels;
        config.sampleRate = sample_rate;
        config.periodSizeInMilliseconds = period_ms;
        config.noDevice = use_device ? MA_FALSE : MA_TRUE;
        const ma_result result = ma_engine_init(&config, &engine_);
        if (result != MA_SUCCESS) {
            return false;
        }
        initialized_ = true;
        return true;
    }

    void reset() {
        if (initialized_) {
            ma_engine_uninit(&engine_);
            initialized_ = false;
        }
    }

    [[nodiscard]] ma_engine* get() noexcept { return initialized_ ? &engine_ : nullptr; }

private:
    ma_engine engine_{};
    bool initialized_ = false;
};

class Voice {
public:
    Voice() = default;
    Voice(const Voice&) = delete;
    Voice& operator=(const Voice&) = delete;

    ~Voice() {
        if (sound_ready_) {
            ma_sound_uninit(&sound_);
        }
        if (buffer_ready_) {
            ma_audio_buffer_uninit(&buffer_);
        }
    }

    bool init(ma_engine* engine, const float* pcm, std::uint64_t frame_count,
              std::uint32_t sample_rate) {
        if (engine == nullptr || pcm == nullptr || frame_count == 0) {
            return false;
        }
        ma_audio_buffer_config buffer_config =
            ma_audio_buffer_config_init(ma_format_f32, 1, frame_count, pcm, nullptr);
        buffer_config.sampleRate = sample_rate;
        if (ma_audio_buffer_init(&buffer_config, &buffer_) != MA_SUCCESS) {
            return false;
        }
        buffer_ready_ = true;
        const ma_result sound_result =
            ma_sound_init_from_data_source(engine, reinterpret_cast<ma_data_source*>(&buffer_),
                                           MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &sound_);
        if (sound_result != MA_SUCCESS) {
            ma_audio_buffer_uninit(&buffer_);
            buffer_ready_ = false;
            return false;
        }
        sound_ready_ = true;
        ma_sound_set_looping(&sound_, MA_FALSE);
        return true;
    }

    void trigger(float gain, float pitch) {
        ma_sound_stop(&sound_);
        (void)ma_sound_seek_to_pcm_frame(&sound_, 0);
        ma_sound_set_volume(&sound_, gain);
        ma_sound_set_pitch(&sound_, pitch);
        (void)ma_sound_start(&sound_);
    }

private:
    ma_audio_buffer buffer_{};
    ma_sound sound_{};
    bool buffer_ready_ = false;
    bool sound_ready_ = false;
};

struct Clip {
    std::vector<float> pcm;
    std::uint32_t sample_rate = kDefaultSampleRate;
    std::vector<std::unique_ptr<Voice>> voices;
    std::size_t next_voice = 0;
};

bool build_voice_pool(Clip& clip, ma_engine* engine) {
    if (engine == nullptr || clip.pcm.empty()) {
        return false;
    }
    clip.voices.reserve(kVoicesPerClip);
    for (std::size_t i = 0; i < kVoicesPerClip; ++i) {
        auto voice = std::make_unique<Voice>();
        if (!voice->init(engine, clip.pcm.data(), static_cast<ma_uint64>(clip.pcm.size()),
                         clip.sample_rate)) {
            return false;
        }
        clip.voices.push_back(std::move(voice));
    }
    return true;
}

class Decoder {
public:
    Decoder() = default;
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    ~Decoder() {
        if (initialized_) {
            ma_decoder_uninit(&decoder_);
        }
    }

    ma_result init(const char* file_path, const ma_decoder_config& config) {
        const ma_result result = ma_decoder_init_file(file_path, &config, &decoder_);
        initialized_ = (result == MA_SUCCESS);
        return result;
    }

    [[nodiscard]] ma_decoder* get() noexcept { return &decoder_; }

private:
    ma_decoder decoder_{};
    bool initialized_ = false;
};

Status decode_sound_file(const std::filesystem::path& path, std::uint32_t sample_rate, Clip& clip) {
    const std::string utf8_path = path_to_utf8(path);
    const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, sample_rate);
    Decoder decoder;
    const ma_result init_result = decoder.init(utf8_path.c_str(), config);
    if (init_result != MA_SUCCESS) {
        const ErrorCode code =
            init_result == MA_IO_ERROR ? ErrorCode::IoError : ErrorCode::AudioError;
        return Status::error(code, "failed to open sound '" + utf8_path +
                                       "': " + ma_result_description(init_result));
    }

    std::array<float, 4096> chunk{};
    for (;;) {
        ma_uint64 frames_read = 0;
        const ma_result read_result = ma_decoder_read_pcm_frames(
            decoder.get(), chunk.data(), static_cast<ma_uint64>(chunk.size()), &frames_read);
        const std::size_t frames_to_copy = static_cast<std::size_t>(
            std::min<ma_uint64>(frames_read, static_cast<ma_uint64>(chunk.size())));
        clip.pcm.insert(clip.pcm.end(), chunk.begin(),
                        chunk.begin() + static_cast<std::ptrdiff_t>(frames_to_copy));
        if (read_result != MA_SUCCESS) {
            if (read_result == MA_AT_END) {
                break;
            }
            return Status::error(ErrorCode::AudioError,
                                 "failed to decode sound '" + utf8_path +
                                     "': " + ma_result_description(read_result));
        }
        if (frames_read == 0) {
            break;
        }
    }

    if (clip.pcm.empty()) {
        return Status::error(ErrorCode::AudioError,
                             "sound file contains no decodable frames: " + utf8_path);
    }
    clip.sample_rate = sample_rate;
    return Status::ok_status();
}

class AudioEngine final : public IAudioEngine {
public:
    ~AudioEngine() override { shutdown(); }

    Status initialize(const AudioConfig& config) override {
        shutdown();
        config_ = config;

        const char* headless_env = std::getenv("AIMTRAINER_AUDIO_HEADLESS");
        const bool force_headless =
            headless_env != nullptr && headless_env[0] != '\0' && headless_env[0] != '0';

        ma_engine* engine = nullptr;
        if (!force_headless &&
            engine_.init(true, kDefaultSampleRate, kDefaultChannels, kDefaultPeriodMs)) {
            engine = engine_.get();
        }
        if (engine == nullptr &&
            engine_.init(false, kDefaultSampleRate, kDefaultChannels, kDefaultPeriodMs)) {
            engine = engine_.get();
        }
        if (engine == nullptr) {
            engine_.reset();
            return Status::error(ErrorCode::AudioError, "failed to initialize audio engine");
        }

        sample_rate_ = ma_engine_get_sample_rate(engine);
        if (sample_rate_ == 0) {
            shutdown();
            return Status::error(ErrorCode::AudioError,
                                 "audio engine reported an invalid sample rate");
        }

        try {
            for (std::size_t i = 0; i < kCueCount; ++i) {
                const auto cue = static_cast<AudioCue>(i);
                auto clip = std::make_unique<Clip>();
                audio_detail::PcmBuffer pcm = audio_detail::synthesize_cue(cue, sample_rate_);
                clip->sample_rate = pcm.sample_rate;
                clip->pcm = std::move(pcm.samples);
                if (!build_voice_pool(*clip, engine)) {
                    shutdown();
                    return Status::error(ErrorCode::AudioError,
                                         "failed to create procedural cue voices");
                }
                procedural_clips_[i] = std::move(clip);
                cue_clips_[i] = procedural_clips_[i].get();
            }
        } catch (const std::bad_alloc&) {
            shutdown();
            return Status::error(ErrorCode::OutOfMemory, "out of memory initializing audio engine");
        } catch (...) {
            shutdown();
            return Status::error(ErrorCode::InternalError,
                                 "unexpected error initializing audio engine");
        }

        initialized_ = true;
        if (initialized_ && engine_.get() != nullptr) {
            ma_engine_set_volume(engine_.get(), config_.muted ? 0.0f : 1.0f);
        }
        return Status::ok_status();
    }

    void shutdown() override {
        procedural_clips_ = {};
        cue_clips_ = {};
        loaded_clips_.clear();
        engine_.reset();
        initialized_ = false;
    }

    void apply_config(const AudioConfig& config) override {
        config_ = config;
        if (initialized_ && engine_.get() != nullptr) {
            ma_engine_set_volume(engine_.get(), config_.muted ? 0.0f : 1.0f);
        }
    }

    Result<SoundHandle> load_sound(const std::filesystem::path& path) override {
        if (!initialized_) {
            return Result<SoundHandle>(ErrorCode::AudioError, "audio engine is not initialized");
        }
        const std::string utf8_path = path_to_utf8(path);
        std::error_code error_code;
        const bool exists = std::filesystem::exists(path, error_code);
        if (error_code) {
            return Result<SoundHandle>(ErrorCode::IoError,
                                       "failed to inspect sound file: " + utf8_path);
        }
        if (!exists) {
            return Result<SoundHandle>(ErrorCode::NotFound, "sound file not found: " + utf8_path);
        }
        if (loaded_clips_.size() + 1 >= static_cast<std::size_t>(SoundHandle::kInvalid)) {
            return Result<SoundHandle>(ErrorCode::AudioError, "too many loaded sounds");
        }

        try {
            auto clip = std::make_unique<Clip>();
            const Status decoded = decode_sound_file(path, sample_rate_, *clip);
            if (!decoded.ok()) {
                return Result<SoundHandle>(decoded.code(), decoded.message());
            }
            if (!build_voice_pool(*clip, engine_.get())) {
                return Result<SoundHandle>(ErrorCode::AudioError,
                                           "failed to allocate playback voices for sound: " +
                                               utf8_path);
            }
            const auto handle_value = static_cast<std::uint32_t>(loaded_clips_.size() + 1);
            loaded_clips_.push_back(std::move(clip));
            return Result<SoundHandle>(SoundHandle{handle_value});
        } catch (const std::bad_alloc&) {
            return Result<SoundHandle>(ErrorCode::OutOfMemory, "out of memory loading sound");
        } catch (...) {
            return Result<SoundHandle>(ErrorCode::InternalError, "unexpected error loading sound");
        }
    }

    Status bind_cue(AudioCue cue, SoundHandle sound) override {
        if (!initialized_) {
            return Status::error(ErrorCode::AudioError, "audio engine is not initialized");
        }
        const auto cue_index = static_cast<std::size_t>(cue);
        if (cue_index >= kCueCount) {
            return Status::error(ErrorCode::InvalidArgument, "invalid audio cue");
        }
        if (!sound.valid() || sound.value == 0 ||
            static_cast<std::size_t>(sound.value) > loaded_clips_.size()) {
            return Status::error(ErrorCode::NotFound, "sound handle not found");
        }
        cue_clips_[cue_index] = loaded_clips_[static_cast<std::size_t>(sound.value - 1)].get();
        return Status::ok_status();
    }

    void play_cue(AudioCue cue, float gain_scale = 1.0f, float pitch_scale = 1.0f) override {
        const auto cue_index = static_cast<std::size_t>(cue);
        if (!initialized_ || cue_index >= kCueCount) {
            return;
        }
        Clip* clip = cue_clips_[cue_index];
        if (clip == nullptr) {
            return;
        }
        const float gain = sanitized_volume(config_.master_volume) *
                           cue_category_volume(config_, cue) * sanitized_volume(gain_scale);
        trigger_clip(*clip, gain, sanitized_pitch(pitch_scale));
    }

    void play_sound(SoundHandle sound, float gain_scale = 1.0f, float pitch_scale = 1.0f) override {
        if (!initialized_ || !sound.valid() || sound.value == 0 ||
            static_cast<std::size_t>(sound.value) > loaded_clips_.size()) {
            return;
        }
        Clip& clip = *loaded_clips_[static_cast<std::size_t>(sound.value - 1)];
        const float gain = sanitized_volume(config_.master_volume) * sanitized_volume(gain_scale);
        trigger_clip(clip, gain, sanitized_pitch(pitch_scale));
    }

    void handle_sim_events(std::span<const SimEvent> events) override {
        if (!initialized_ || events.empty()) {
            return;
        }
        for (const SimEvent& event : events) {
            switch (event.type) {
            case SimEvent::Type::CountdownTick:
                play_cue(AudioCue::CountdownTick);
                break;
            case SimEvent::Type::RunStarted:
                play_cue(AudioCue::CountdownGo);
                break;
            case SimEvent::Type::ShotFired:
                break;
            case SimEvent::Type::TargetHit: {
                bool killed_in_batch = false;
                for (const SimEvent& other : events) {
                    if (other.type == SimEvent::Type::TargetKilled &&
                        other.target_id == event.target_id) {
                        killed_in_batch = true;
                        break;
                    }
                }
                if (!killed_in_batch) {
                    play_cue(AudioCue::Hit);
                }
                break;
            }
            case SimEvent::Type::TargetKilled:
                play_cue(AudioCue::Kill);
                break;
            case SimEvent::Type::ShotMissed:
                play_cue(AudioCue::Miss);
                break;
            case SimEvent::Type::TrackingTickHit:
                play_cue(AudioCue::TrackingTick);
                break;
            case SimEvent::Type::TrackingTickMiss:
                break;
            case SimEvent::Type::RunCompleted:
                play_cue(AudioCue::RunComplete);
                break;
            }
        }
    }

private:
    void trigger_clip(Clip& clip, float gain, float pitch) {
        if (config_.muted || clip.voices.empty()) {
            return;
        }
        const std::size_t voice_index = clip.next_voice % clip.voices.size();
        clip.next_voice = (voice_index + 1) % clip.voices.size();
        clip.voices[voice_index]->trigger(gain, pitch);
    }

    EngineHolder engine_;
    AudioConfig config_{};
    std::uint32_t sample_rate_ = kDefaultSampleRate;
    std::array<std::unique_ptr<Clip>, kCueCount> procedural_clips_{};
    std::array<Clip*, kCueCount> cue_clips_{};
    std::vector<std::unique_ptr<Clip>> loaded_clips_;
    bool initialized_ = false;
};

} // namespace

std::unique_ptr<IAudioEngine> create_audio_engine() {
    return std::make_unique<AudioEngine>();
}

} // namespace aim
