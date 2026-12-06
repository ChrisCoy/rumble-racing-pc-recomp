#include "rr/platform/media.h"

#include <algorithm>
#include <cstdint>
#include <vector>

extern "C" {
#include "mpeg2.h"
}

namespace rr::platform {

namespace {

inline uint8_t clamp_u8(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

// Convert 4:2:0 YCbCr (BT.601 studio range) to RGBA8.
void yuv420_to_rgba(
    const uint8_t* y_plane, const uint8_t* u_plane, const uint8_t* v_plane,
    uint32_t width, uint32_t height, uint32_t y_stride, uint32_t uv_stride,
    uint8_t* rgba)
{
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* y_row = y_plane + y * y_stride;
        const uint8_t* u_row = u_plane + (y >> 1) * uv_stride;
        const uint8_t* v_row = v_plane + (y >> 1) * uv_stride;
        uint8_t* dst = rgba + y * width * 4;
        for (uint32_t x = 0; x < width; ++x) {
            const int Y = static_cast<int>(y_row[x]) - 16;
            const int U = static_cast<int>(u_row[x >> 1]) - 128;
            const int V = static_cast<int>(v_row[x >> 1]) - 128;
            const int c = 298 * Y + 128;
            dst[0] = clamp_u8((c + 409 * V) >> 8);
            dst[1] = clamp_u8((c - 100 * U - 208 * V) >> 8);
            dst[2] = clamp_u8((c + 516 * U) >> 8);
            dst[3] = 255;
            dst += 4;
        }
    }
}

} // namespace

struct Mpeg2Decoder::Impl {
    mpeg2dec_t*          dec = nullptr;
    const mpeg2_info_t*  info = nullptr;
    std::vector<uint8_t> rgba_buf;
    bool                 flushed = false;
};

Mpeg2Decoder::Mpeg2Decoder() : impl_(std::make_unique<Impl>()) {}

Mpeg2Decoder::~Mpeg2Decoder() {
    shutdown();
}

bool Mpeg2Decoder::init() {
    shutdown();
    impl_->dec = mpeg2_init();
    if (!impl_->dec) return false;
    impl_->info = mpeg2_info(impl_->dec);
    impl_->flushed = false;
    return impl_->info != nullptr;
}

void Mpeg2Decoder::shutdown() {
    if (impl_ && impl_->dec) {
        mpeg2_close(impl_->dec);
        impl_->dec = nullptr;
        impl_->info = nullptr;
    }
    if (impl_) {
        impl_->rgba_buf.clear();
        impl_->flushed = false;
    }
}

void Mpeg2Decoder::feed(const uint8_t* data, size_t size) {
    if (!impl_->dec || !data || size == 0) return;
    mpeg2_buffer(impl_->dec, const_cast<uint8_t*>(data), const_cast<uint8_t*>(data + size));
}

void Mpeg2Decoder::flush() {
    if (!impl_->dec || impl_->flushed) return;
    impl_->flushed = true;
    // Append a sequence_end_code (00 00 01 B7) so libmpeg2 emits the final buffered frame.
    static const uint8_t kSeqEnd[4] = {0x00, 0x00, 0x01, 0xB7};
    mpeg2_buffer(impl_->dec, const_cast<uint8_t*>(kSeqEnd), const_cast<uint8_t*>(kSeqEnd + 4));
}

bool Mpeg2Decoder::next_frame(VideoFrame& out) {
    if (!impl_->dec || !impl_->info) return false;

    for (;;) {
        const mpeg2_state_t state = mpeg2_parse(impl_->dec);
        switch (state) {
        case STATE_BUFFER:
            return false;
        case STATE_SLICE:
        case STATE_END:
        case STATE_INVALID_END:
            if (impl_->info->display_fbuf && impl_->info->sequence) {
                const uint32_t w = impl_->info->sequence->picture_width;
                const uint32_t h = impl_->info->sequence->picture_height;
                const uint32_t y_stride = impl_->info->sequence->width;
                const uint32_t uv_stride = impl_->info->sequence->chroma_width;
                if (w > 0 && h > 0) {
                    impl_->rgba_buf.resize(static_cast<size_t>(w) * h * 4);
                    yuv420_to_rgba(
                        impl_->info->display_fbuf->buf[0],
                        impl_->info->display_fbuf->buf[1],
                        impl_->info->display_fbuf->buf[2],
                        w, h, y_stride, uv_stride,
                        impl_->rgba_buf.data());
                    out.width  = w;
                    out.height = h;
                    out.rgba   = impl_->rgba_buf.data();
                    return true;
                }
            }
            if (state == STATE_END || state == STATE_INVALID_END) {
                return false;
            }
            break;
        default:
            break;
        }
    }
}

} // namespace rr::platform
