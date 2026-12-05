// Headless video backend (RR_VIDEO_BACKEND=NULL): used by CI/tests and as a porting stub.
#include "rr/platform/video.h"

namespace rr::platform {

struct Video::Impl {
    uint32_t w = 0, h = 0;
    uint32_t next_id = 1;
    bool ready = false;
    RenderState rs;
};

Video::Video() : impl_(new Impl) {}
Video::~Video() {
    shutdown();
    delete impl_;
}

bool Video::init(const VideoConfig& cfg) {
    impl_->w = cfg.width;
    impl_->h = cfg.height;
    impl_->ready = true;
    return true;
}
void Video::shutdown() { impl_->ready = false; }
bool Video::is_ready() const { return impl_->ready; }
bool Video::should_close() const { return false; }
void Video::begin_frame(Color8) {}
void Video::end_frame() {}
TextureHandle Video::create_texture_rgba8(uint32_t, uint32_t, const uint8_t*) {
    return {impl_->next_id++};
}
void Video::destroy_texture(TextureHandle) {}
RenderTargetHandle Video::create_render_target(uint32_t, uint32_t) { return {impl_->next_id++}; }
void Video::destroy_render_target(RenderTargetHandle) {}
void Video::begin_render_target(RenderTargetHandle) {}
void Video::end_render_target() {}
TextureHandle Video::render_target_texture(RenderTargetHandle rt) const { return {rt.id}; }
void Video::draw_quad_2d(float, float, float, float, Color8) {}
void Video::draw_texture_2d(TextureHandle, float, float, float, float, Color8) {}
void Video::set_render_state(const RenderState& rs) { impl_->rs = rs; }
const RenderState& Video::render_state() const { return impl_->rs; }
void Video::draw_debug_cube(float) {}
uint32_t Video::width() const { return impl_->w; }
uint32_t Video::height() const { return impl_->h; }

} // namespace rr::platform
