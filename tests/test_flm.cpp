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
    return (i.chunks > 0 && i.pictures > 0 && i.width == 512 && i.height == 448) ? 0 : 1;
}
