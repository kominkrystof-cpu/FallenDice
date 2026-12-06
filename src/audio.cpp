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

#define MA_NO_DECODING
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

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kMinPitchHz = 40.0f;
constexpr float kMaxPitchHz = 4000.0f;
constexpr float kMinDurationMs = 40.0f;
constexpr float kMaxDurationMs = 1000.0f;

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
    enabled_ = false;
    initialized_ = false;
}

void Audio::playBlip(float pitchHz, float durationMs, float amplitude) {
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

    queue_[write % static_cast<std::uint32_t>(kQueueSize)] = command;
    queueWrite_.store(write + 1, std::memory_order_release);
}

void Audio::startVoice(const BlipCommand& command) {
    Voice* voice = nullptr;
    for (Voice& candidate : voices_) {
        if (!candidate.active) {
            voice = &candidate;
            break;
        }
    }
    if (voice == nullptr) {
        voice = &voices_[0];
        for (Voice& candidate : voices_) {
            if (candidate.remainingSamples < voice->remainingSamples) {
                voice = &candidate;
            }
        }
    }

    voice->active = true;
    voice->phase = 0.0f;
    voice->phaseIncrement =
        command.pitchHz / static_cast<float>(sampleRate_);
    voice->totalSamples =
        std::max(1.0f, command.durationMs * 0.001f *
                           static_cast<float>(sampleRate_));
    voice->remainingSamples = voice->totalSamples;
    voice->amplitude = command.amplitude;
}

void Audio::render(float* output, std::uint32_t frameCount) {
    std::uint32_t read = queueRead_.load(std::memory_order_relaxed);
    const std::uint32_t write = queueWrite_.load(std::memory_order_acquire);
    while (read != write) {
        startVoice(queue_[read % static_cast<std::uint32_t>(kQueueSize)]);
        ++read;
    }
    queueRead_.store(read, std::memory_order_release);

    for (std::uint32_t frame = 0; frame < frameCount; ++frame) {
        float sample = 0.0f;

        for (Voice& voice : voices_) {
            if (!voice.active) {
                continue;
            }

            const float progress =
                std::clamp(1.0f - voice.remainingSamples / voice.totalSamples,
                           0.0f, 1.0f);
            const float envelope = std::sin(kPi * progress);
            sample += std::sin(voice.phase * kTwoPi) * envelope *
                      voice.amplitude;

            voice.phase += voice.phaseIncrement;
            if (voice.phase >= 1.0f) {
                voice.phase -= std::floor(voice.phase);
            }
            voice.remainingSamples -= 1.0f;
            if (voice.remainingSamples <= 0.0f) {
                voice.active = false;
            }
        }

        output[frame] = std::clamp(sample, -1.0f, 1.0f);
    }
}

} // namespace fd
