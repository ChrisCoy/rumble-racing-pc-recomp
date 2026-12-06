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
    std::vector<rr::flm::AudioChunk> audio_chunks;
    auto i = rr::flm::demux_mpeg(d.data(), d.size(), es, &audio_chunks);
    std::printf("chunks=%zu audio_chunks=%zu pictures=%zu %ux%u es=%zu\n",
                i.chunks, i.audio_chunks, i.pictures, i.width, i.height, es.size());
    std::printf("I=%zu P=%zu B=%zu mpeg2=%d\n", i.pictures_i, i.pictures_p, i.pictures_b, (int)i.mpeg2);
    if (!i.mpeg2 || i.pictures_i + i.pictures_p + i.pictures_b != i.pictures || !i.pictures_b) return 1;
    if (i.chunks < 600 || i.pictures == 0 || i.width != 512 || i.height != 448) return 1;
    if (audio_chunks.size() != i.audio_chunks || audio_chunks.size() < 5) return 1;

    rr::flm::VagStereoState vag_state;
    std::vector<int16_t> ch_l, ch_r;
    size_t audio_frames = 0;
    int32_t peak_l = 0, peak_r = 0;
    size_t stereo_diff = 0;
    for (const auto &ac : audio_chunks) {
        const uint32_t n = rr::flm::decode_mgav_stereo(d.data() + ac.offset, ac.size, vag_state, ch_l, ch_r);
        audio_frames += n;
        for (uint32_t k = 0; k < n; ++k) {
            const int32_t al = ch_l[k] < 0 ? -static_cast<int32_t>(ch_l[k]) : static_cast<int32_t>(ch_l[k]);
            const int32_t ar = ch_r[k] < 0 ? -static_cast<int32_t>(ch_r[k]) : static_cast<int32_t>(ch_r[k]);
            if (al > peak_l) peak_l = al;
            if (ar > peak_r) peak_r = ar;
            if (ch_l[k] != ch_r[k]) ++stereo_diff;
        }
    }
    std::printf("mgav_frames=%zu (%.2fs @ %u Hz) peak_l=%d peak_r=%d stereo_diff=%zu\n",
                audio_frames, static_cast<double>(audio_frames) / rr::flm::kMgavSampleRate,
                rr::flm::kMgavSampleRate, peak_l, peak_r, stereo_diff);
    if (audio_frames < 100000 || peak_l < 1000 || peak_r < 1000 || stereo_diff == 0) return 1;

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
