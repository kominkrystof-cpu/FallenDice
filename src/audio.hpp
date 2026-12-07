#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

struct ma_decoder;
struct ma_device;

namespace fd {

enum class Waveform {
    Sine,
    Square,
    Triangle,
};

class Audio {
public:
    Audio();
    ~Audio();

    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    // Returns false when no playback device is available. The game keeps
    // running in that case; playBlip() simply does nothing.
    bool init();
    void shutdown();
    bool enabled() const { return enabled_; }

    // Pitch is in Hz, duration in milliseconds, amplitude is 0..1. Generates a
    // short in-memory blip; no audio files or streaming are involved. A new
    // blip replaces the previous one.
    void playBlip(float pitchHz, float durationMs, float amplitude = 0.25f,
                  Waveform waveform = Waveform::Square);

    // Streams a music track from disk and loops it. A new path replaces the
    // previous track; the same active path is left alone. Returns false when
    // audio is disabled or the file cannot be decoded.
    bool playMusic(const std::string& path, float volume = 0.45f,
                   float fadeSeconds = 0.8f, bool loop = true);
    void stopMusic(float fadeSeconds = 0.8f);

private:
    static constexpr int kQueueSize = 64;
    static constexpr int kMusicScratchFrames = 4096;

    struct Voice {
        bool active = false;
        float phase = 0.0f;
        float phaseIncrement = 0.0f;
        float remainingSamples = 0.0f;
        float totalSamples = 0.0f;
        float amplitude = 0.0f;
        Waveform waveform = Waveform::Square;
    };

    struct BlipCommand {
        float pitchHz = 0.0f;
        float durationMs = 0.0f;
        float amplitude = 0.0f;
        Waveform waveform = Waveform::Square;
    };

    void render(float* output, std::uint32_t frameCount);
    void startVoice(const BlipCommand& command);
    void setMusicTarget(float target, float fadeSeconds);

    ma_device* device_ = nullptr;
    bool initialized_ = false;
    bool enabled_ = false;
    int sampleRate_ = 48000;

    Voice voice_{};
    std::array<BlipCommand, kQueueSize> queue_{};
    std::atomic<std::uint32_t> queueWrite_{0};
    std::atomic<std::uint32_t> queueRead_{0};

    std::mutex musicMutex_;
    ma_decoder* musicDecoder_ = nullptr;
    std::string musicPath_;
    std::array<float, kMusicScratchFrames> musicScratch_{};
    float musicGain_ = 0.0f;
    float musicTargetGain_ = 0.0f;
    float musicFadeStep_ = 1.0f;
    bool musicActive_ = false;
    bool musicLoop_ = true;
};

} // namespace fd
