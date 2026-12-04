// Silent audio backend (RR_AUDIO_BACKEND=NULL).
#include "rr/platform/audio.h"

namespace rr::platform {

struct Audio::Impl {
    bool ready = false;
};

Audio::Audio() : impl_(new Impl) {}
Audio::~Audio() {
    shutdown();
    delete impl_;
}
bool Audio::init(uint32_t) {
    impl_->ready = true;
    return true;
}
void Audio::shutdown() { impl_->ready = false; }
bool Audio::is_ready() const { return impl_->ready; }
void Audio::play_test_tone(float, float) {}
void Audio::stop_test_tone() {}
uint64_t Audio::frames_rendered() const { return 0; }

} // namespace rr::platform
