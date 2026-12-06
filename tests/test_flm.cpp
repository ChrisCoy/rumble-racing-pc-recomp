#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include "rr/engine/flm_demux.hpp"
#include "rr/platform/media.h"

int main() {
    const char *dir = std::getenv("RR_DISC_DIR");
    std::string p = std::string(dir ? dir : "ps2gamefiles/extracted") + "/DATA/OPENING/EAGAMES.FLM";
    std::ifstream f(p, std::ios::binary);
    if (!f) { std::printf("skip: %s not found\n", p.c_str()); return 0; }
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {}), es;
    auto i = rr::flm::demux_mpeg(d.data(), d.size(), es);
    std::printf("chunks=%zu audio_chunks=%zu pictures=%zu %ux%u es=%zu\n",
                i.chunks, i.audio_chunks, i.pictures, i.width, i.height, es.size());
    std::printf("I=%zu P=%zu B=%zu mpeg2=%d\n", i.pictures_i, i.pictures_p, i.pictures_b, (int)i.mpeg2);
    if (!i.mpeg2 || i.pictures_i + i.pictures_p + i.pictures_b != i.pictures || !i.pictures_b) return 1;
    if (i.chunks < 600 || i.pictures == 0 || i.width != 512 || i.height != 448) return 1;

    rr::platform::Mpeg2Decoder dec;
    if (!dec.init()) { std::printf("Mpeg2Decoder::init failed\n"); return 1; }
    dec.feed(es.data(), es.size());
    rr::platform::VideoFrame frame{};
    size_t decoded = 0;
    size_t non_black = 0;
    while (dec.next_frame(frame)) {
        if (frame.width != 512 || frame.height != 448 || !frame.rgba) return 1;
        ++decoded;
        // Sample center pixel to verify non-trivial decoded pixels on at least some frames
        const size_t mid = (static_cast<size_t>(frame.height / 2) * frame.width + frame.width / 2) * 4;
        if (frame.rgba[mid] > 16 || frame.rgba[mid + 1] > 16 || frame.rgba[mid + 2] > 16) ++non_black;
    }
    dec.flush();
    while (dec.next_frame(frame)) {
        if (frame.width != 512 || frame.height != 448 || !frame.rgba) return 1;
        ++decoded;
    }
    std::printf("decoded_frames=%zu non_black_center=%zu\n", decoded, non_black);
    return (decoded >= 100 && non_black > 10) ? 0 : 1;
}
