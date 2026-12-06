#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "miniaudio.h"

#include "rr/platform/audio.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rr::platform {

struct Audio::Impl {
    ma_device device{};
    bool ready = false;
    std::atomic<bool> tone_on{false};
    std::atomic<float> freq{440.0f};
    std::atomic<float> gain{0.15f};
    std::atomic<uint64_t> frames{0};
    std::atomic<Audio::MixCallback> mix_cb{nullptr};
    double phase = 0.0;
    uint32_t sample_rate = 48000;
    // RR_AUDIO_DUMP=<file>: raw interleaved stereo float32 tee of exactly what the device plays (parity pipeline).
    // Flushed every callback so a TerminateProcess exit loses nothing; sample index == frames_rendered().
    FILE* dump = nullptr;
};

namespace {

void data_callback(ma_device* dev, void* out, const void*, ma_uint32 frame_count) {
    auto* impl = static_cast<Audio::Impl*>(dev->pUserData);
    auto* f = static_cast<float*>(out);
    auto cb = impl->mix_cb.load(std::memory_order_acquire);
    if (cb) {
        cb(f, frame_count, impl->sample_rate);
    } else {
        const bool on = impl->tone_on.load(std::memory_order_relaxed);
        const double inc = 6.283185307179586 * impl->freq.load(std::memory_order_relaxed) /
                           static_cast<double>(impl->sample_rate);
        const float g = impl->gain.load(std::memory_order_relaxed);
        for (ma_uint32 i = 0; i < frame_count; ++i) {
            const float s = on ? static_cast<float>(std::sin(impl->phase)) * g : 0.0f;
            impl->phase += inc;
            if (impl->phase > 6.283185307179586) {
                impl->phase -= 6.283185307179586;
            }
            f[i * 2 + 0] = s;
            f[i * 2 + 1] = s;
        }
    }
    if (impl->dump) {
        std::fwrite(f, sizeof(float) * 2, frame_count, impl->dump);
        std::fflush(impl->dump);
    }
    impl->frames.fetch_add(frame_count, std::memory_order_relaxed);
}

} // namespace

Audio::Audio() : impl_(new Impl) {}
Audio::~Audio() {
    shutdown();
    delete impl_;
}

bool Audio::init(uint32_t sample_rate) {
    if (impl_->ready) {
        return true;
    }
    impl_->sample_rate = sample_rate;
    if (const char* dump = std::getenv("RR_AUDIO_DUMP"); dump && *dump && !impl_->dump) {
        impl_->dump = std::fopen(dump, "wb");
    }
    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = sample_rate;
    cfg.dataCallback = data_callback;
    cfg.pUserData = impl_;
    if (ma_device_init(nullptr, &cfg, &impl_->device) != MA_SUCCESS) {
        return false;
    }
    if (ma_device_start(&impl_->device) != MA_SUCCESS) {
        ma_device_uninit(&impl_->device);
        return false;
    }
    impl_->ready = true;
    return true;
}

void Audio::shutdown() {
    if (impl_->ready) {
        ma_device_uninit(&impl_->device);
        impl_->ready = false;
    }
    if (impl_->dump) {
        std::fclose(impl_->dump);
        impl_->dump = nullptr;
    }
}

bool Audio::is_ready() const { return impl_->ready; }

void Audio::play_test_tone(float freq_hz, float gain) {
    impl_->freq = freq_hz;
    impl_->gain = gain;
    impl_->tone_on = true;
}
void Audio::stop_test_tone() { impl_->tone_on = false; }
void Audio::set_mix_callback(MixCallback cb) {
    impl_->mix_cb.store(cb, std::memory_order_release);
}
uint64_t Audio::frames_rendered() const { return impl_->frames.load(); }

} // namespace rr::platform
