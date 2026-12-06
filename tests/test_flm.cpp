#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include "rr/engine/flm_demux.hpp"
int main() {
    const char *dir = std::getenv("RR_DISC_DIR");
    std::string p = std::string(dir ? dir : "ps2gamefiles/extracted") + "/DATA/OPENING/EAGAMES.FLM";
    std::ifstream f(p, std::ios::binary);
    if (!f) { std::printf("skip: %s not found\n", p.c_str()); return 0; }
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {}), es;
    auto i = rr::flm::demux_mpeg(d.data(), d.size(), es);
    std::printf("chunks=%zu pictures=%zu %ux%u es=%zu\n", i.chunks, i.pictures, i.width, i.height, es.size());
    std::printf("I=%zu P=%zu B=%zu mpeg2=%d\n", i.pictures_i, i.pictures_p, i.pictures_b, (int)i.mpeg2);
    if (!i.mpeg2 || i.pictures_i + i.pictures_p + i.pictures_b != i.pictures || !i.pictures_b) return 1;
    return (i.chunks > 0 && i.pictures > 0 && i.width == 512 && i.height == 448) ? 0 : 1;
}
