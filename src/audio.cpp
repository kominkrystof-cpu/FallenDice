#include "audio.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif

extern "C" {
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY
}

#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace fd {
namespace {

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kMinPitchHz = 40.0f;
constexpr float kMaxPitchHz = 4000.0f;
constexpr float kMinDurationMs = 5.0f;
constexpr float kMaxDurationMs = 1000.0f;
constexpr float kAttackMs = 2.0f;

} // namespace

Audio::Audio() = default;

Audio::~Audio() {
    shutdown();
}

bool Audio::init() {
    if (initialized_) {
        return enabled_;
    }
    initialized_ = true;

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = 1;
    config.sampleRate = static_cast<ma_uint32>(sampleRate_);
    config.periodSizeInMilliseconds = 10;
    config.pUserData = this;
    config.dataCallback = [](ma_device* device, void* output, const void* input,
                             ma_uint32 frameCount) {
        (void)input;
        auto* audio = static_cast<Audio*>(device->pUserData);
        audio->render(static_cast<float*>(output),
                      static_cast<std::uint32_t>(frameCount));
    };

    device_ = new (std::nothrow) ma_device{};
    if (device_ == nullptr) {
        std::fprintf(stderr, "Audio: out of memory; sound disabled.\n");
        enabled_ = false;
        return false;
    }

    std::fprintf(stderr,
                 "Audio: initializing playback (requested %d Hz, f32 mono)\n",
                 sampleRate_);
    ma_result result = ma_device_init(nullptr, &config, device_);
    if (result != MA_SUCCESS) {
        std::fprintf(stderr,
                     "Audio: ma_device_init failed: result=%d (%s); sound "
                     "disabled.\n",
                     static_cast<int>(result), ma_result_description(result));
        delete device_;
        device_ = nullptr;
        enabled_ = false;
        return false;
    }

    const char* backend =
        device_->pContext != nullptr
            ? ma_get_backend_name(device_->pContext->backend)
            : "unknown";
    const char* deviceName = device_->playback.name[0] != '\0'
                                 ? device_->playback.name
                                 : "(default)";
    std::fprintf(
        stderr,
        "Audio: ma_device_init ok: backend=%s device=\"%s\" sampleRate=%u "
        "internalSampleRate=%u format=%s channels=%u internalFormat=%s "
        "internalChannels=%u\n",
        backend, deviceName, device_->sampleRate,
        device_->playback.internalSampleRate,
        ma_get_format_name(device_->playback.format),
        device_->playback.channels,
        ma_get_format_name(device_->playback.internalFormat),
        device_->playback.internalChannels);

    std::fprintf(stderr, "Audio: calling ma_device_start()\n");
    result = ma_device_start(device_);
    if (result != MA_SUCCESS) {
        std::fprintf(stderr,
                     "Audio: ma_device_start failed: result=%d (%s); sound "
                     "disabled.\n",
                     static_cast<int>(result), ma_result_description(result));
        ma_device_uninit(device_);
        delete device_;
        device_ = nullptr;
        enabled_ = false;
        return false;
    }

    enabled_ = true;
    std::fprintf(stderr, "Audio: ma_device_start ok; playback ready.\n");
    return true;
}

void Audio::shutdown() {
    if (device_ != nullptr) {
        ma_device_uninit(device_);
        delete device_;
        device_ = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(musicMutex_);
        if (musicDecoder_ != nullptr) {
            ma_decoder_uninit(musicDecoder_);
            delete musicDecoder_;
            musicDecoder_ = nullptr;
        }
        musicActive_ = false;
        musicGain_ = 0.0f;
        musicTargetGain_ = 0.0f;
    }
    musicPath_.clear();
    enabled_ = false;
    initialized_ = false;
}

void Audio::playBlip(float pitchHz, float durationMs, float amplitude,
                     Waveform waveform) {
    if (!enabled_ || pitchHz <= 0.0f || durationMs <= 0.0f ||
        amplitude <= 0.0f) {
        return;
    }

    const std::uint32_t write = queueWrite_.load(std::memory_order_relaxed);
    const std::uint32_t read = queueRead_.load(std::memory_order_acquire);
    if (write - read >= static_cast<std::uint32_t>(kQueueSize)) {
        return;
    }

    BlipCommand command;
    command.pitchHz = std::clamp(pitchHz, kMinPitchHz, kMaxPitchHz);
    command.durationMs =
        std::clamp(durationMs, kMinDurationMs, kMaxDurationMs);
    command.amplitude = std::clamp(amplitude, 0.0f, 1.0f);
    command.waveform = waveform;

    queue_[write % static_cast<std::uint32_t>(kQueueSize)] = command;
    queueWrite_.store(write + 1, std::memory_order_release);
}

bool Audio::playMusic(const std::string& path, float volume,
                      float fadeSeconds, bool loop) {
    if (!enabled_ || path.empty()) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(musicMutex_);
        if (musicDecoder_ != nullptr && musicPath_ == path) {
            if (!musicActive_) {
                if (ma_decoder_seek_to_pcm_frame(musicDecoder_, 0) !=
                    MA_SUCCESS) {
                    return false;
                }
                musicActive_ = true;
                musicGain_ = 0.0f;
            }
            musicLoop_ = loop;
            setMusicTarget(volume, fadeSeconds);
            return true;
        }
    }

    auto* decoder = new (std::nothrow) ma_decoder{};
    if (decoder == nullptr) {
        std::fprintf(stderr,
                     "Audio: out of memory opening music '%s'; continuing "
                     "without it.\n",
                     path.c_str());
        return false;
    }

    const ma_decoder_config config =
        ma_decoder_config_init(ma_format_f32, 1,
                               static_cast<ma_uint32>(sampleRate_));
    const ma_result result = ma_decoder_init_file(path.c_str(), &config, decoder);
    if (result != MA_SUCCESS) {
        std::fprintf(stderr,
                     "Audio: cannot open music '%s': result=%d (%s); "
                     "continuing without it.\n",
                     path.c_str(), static_cast<int>(result),
                     ma_result_description(result));
        delete decoder;
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(musicMutex_);
        if (musicDecoder_ != nullptr) {
            ma_decoder_uninit(musicDecoder_);
            delete musicDecoder_;
        }
        musicDecoder_ = decoder;
        musicPath_ = path;
        musicLoop_ = loop;
        musicActive_ = true;
        musicGain_ = 0.0f;
        setMusicTarget(volume, fadeSeconds);
    }

    std::fprintf(stderr, "Audio: music '%s' started%s\n", path.c_str(),
                 loop ? " (looping)" : "");
    return true;
}

void Audio::stopMusic(float fadeSeconds) {
    std::lock_guard<std::mutex> lock(musicMutex_);
    if (musicDecoder_ == nullptr) {
        return;
    }
    setMusicTarget(0.0f, fadeSeconds);
}

void Audio::setMusicTarget(float target, float fadeSeconds) {
    musicTargetGain_ = std::clamp(target, 0.0f, 1.0f);
    if (fadeSeconds <= 0.0f || sampleRate_ <= 0) {
        musicGain_ = musicTargetGain_;
        musicFadeStep_ = 1.0f;
        if (musicGain_ <= 0.0f) {
            musicActive_ = false;
        }
        return;
    }

    const float delta = std::fabs(musicTargetGain_ - musicGain_);
    musicFadeStep_ = delta / (fadeSeconds * static_cast<float>(sampleRate_));
    if (musicFadeStep_ <= 0.0f) {
        musicFadeStep_ = 1.0f;
    }
}

void Audio::startVoice(const BlipCommand& command) {
    voice_.active = true;
    voice_.phase = 0.0f;
    voice_.phaseIncrement =
        command.pitchHz / static_cast<float>(sampleRate_);
    voice_.totalSamples =
        std::max(1.0f, command.durationMs * 0.001f *
                           static_cast<float>(sampleRate_));
    voice_.remainingSamples = voice_.totalSamples;
    voice_.amplitude = command.amplitude;
    voice_.waveform = command.waveform;
}

void Audio::render(float* output, std::uint32_t frameCount) {
    std::uint32_t read = queueRead_.load(std::memory_order_relaxed);
    const std::uint32_t write = queueWrite_.load(std::memory_order_acquire);
    while (read != write) {
        startVoice(queue_[read % static_cast<std::uint32_t>(kQueueSize)]);
        ++read;
    }
    queueRead_.store(read, std::memory_order_release);

    std::lock_guard<std::mutex> musicLock(musicMutex_);
    std::uint32_t musicRemaining = 0;
    std::uint32_t musicIndex = 0;

    for (std::uint32_t frame = 0; frame < frameCount; ++frame) {
        if (musicIndex >= musicRemaining && musicActive_ &&
            musicDecoder_ != nullptr) {
            const std::uint32_t framesToRead = std::min<std::uint32_t>(
                kMusicScratchFrames, frameCount - frame);
            ma_uint64 framesRead = 0;
            ma_result result = ma_decoder_read_pcm_frames(
                musicDecoder_, musicScratch_.data(), framesToRead,
                &framesRead);
            if (framesRead == 0 && musicLoop_ &&
                ma_decoder_seek_to_pcm_frame(musicDecoder_, 0) == MA_SUCCESS) {
                result = ma_decoder_read_pcm_frames(
                    musicDecoder_, musicScratch_.data(), framesToRead,
                    &framesRead);
            }
            if (framesRead == 0 || result != MA_SUCCESS) {
                musicActive_ = false;
            }
            musicRemaining = static_cast<std::uint32_t>(framesRead);
            musicIndex = 0;
        }

        float musicSample = 0.0f;
        if (musicIndex < musicRemaining) {
            musicSample = musicScratch_[musicIndex] * musicGain_;
            ++musicIndex;

            if (musicGain_ < musicTargetGain_) {
                musicGain_ = std::min(musicTargetGain_,
                                      musicGain_ + musicFadeStep_);
            } else if (musicGain_ > musicTargetGain_) {
                musicGain_ = std::max(musicTargetGain_,
                                      musicGain_ - musicFadeStep_);
            }

            if (musicTargetGain_ <= 0.0f && musicGain_ <= 0.0f) {
                musicActive_ = false;
                musicRemaining = 0;
            }
        }

        float sample = musicSample;

        if (voice_.active) {
            const float total = voice_.totalSamples;
            const float attackSamples =
                std::min(kAttackMs * 0.001f * static_cast<float>(sampleRate_),
                         total * 0.5f);
            const float decaySamples = total - attackSamples;
            const float elapsed = total - voice_.remainingSamples;

            float envelope = 0.0f;
            if (elapsed < attackSamples) {
                envelope = attackSamples > 0.0f ? elapsed / attackSamples : 1.0f;
            } else {
                const float decayRemaining = voice_.remainingSamples - 1.0f;
                envelope = decaySamples > 0.0f ? decayRemaining / decaySamples
                                               : 0.0f;
            }
            envelope = std::clamp(envelope, 0.0f, 1.0f);

            float wave = 0.0f;
            switch (voice_.waveform) {
            case Waveform::Sine:
                wave = std::sin(voice_.phase * kTwoPi);
                break;
            case Waveform::Square:
                wave = voice_.phase < 0.5f ? 1.0f : -1.0f;
                break;
            case Waveform::Triangle:
                wave = 1.0f - 4.0f * std::fabs(voice_.phase - 0.5f);
                break;
            }

            sample += wave * envelope * voice_.amplitude;

            voice_.phase += voice_.phaseIncrement;
            if (voice_.phase >= 1.0f) {
                voice_.phase -= std::floor(voice_.phase);
            }
            voice_.remainingSamples -= 1.0f;
            if (voice_.remainingSamples <= 0.0f) {
                voice_.active = false;
            }
        }

        output[frame] = std::clamp(sample, -1.0f, 1.0f);
    }
}

} // namespace fd
