#pragma once

#include <cstdint>

namespace rr::platform {

// Portable audio output backend (miniaudio on Desktop; WebAudio via Emscripten).
class Audio {
public:
    Audio();
    ~Audio();
    Audio(const Audio&)            = delete;
    Audio& operator=(const Audio&) = delete;

    bool init(uint32_t sample_rate = 48000);
    void shutdown();
    bool is_ready() const;

    // Procedural sine tone (M0 test). Stays on until stop_test_tone().
    void play_test_tone(float freq_hz = 440.0f, float gain = 0.15f);
    void stop_test_tone();

    // Optional stereo float32 mix callback invoked on the audio device thread.
    // Callback receives interleaved stereo floats `out` (`frame_count * 2` floats) and `sample_rate`.
    using MixCallback = void (*)(float* out_stereo, uint32_t frame_count, uint32_t sample_rate);
    void set_mix_callback(MixCallback cb);

    // Number of PCM frames the device callback has pulled (test hook).
    uint64_t frames_rendered() const;

    struct Impl; // backend-private (public only so backend callbacks can name it)

private:
    Impl* impl_ = nullptr;
};

} // namespace rr::platform
