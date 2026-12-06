#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace rr::platform {

struct VideoFrame {
    uint32_t       width  = 0;
    uint32_t       height = 0;
    const uint8_t* rgba   = nullptr; // width * height * 4 bytes, valid until next next_frame()/shutdown()
};

// Portable MPEG-2 elementary stream video decoder (libmpeg2 on PC, WebCodecs/WASM later).
class Mpeg2Decoder {
public:
    Mpeg2Decoder();
    ~Mpeg2Decoder();
    Mpeg2Decoder(const Mpeg2Decoder&)            = delete;
    Mpeg2Decoder& operator=(const Mpeg2Decoder&) = delete;

    bool init();
    void shutdown();

    // Feed a chunk of MPEG-2 elementary stream bytes.
    void feed(const uint8_t* data, size_t size);

    // Pull the next decoded RGBA8 frame, if ready. Returns true if a frame was produced.
    bool next_frame(VideoFrame& out);

    // Signal end-of-stream so any buffered frames can be pulled via next_frame().
    void flush();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace rr::platform
