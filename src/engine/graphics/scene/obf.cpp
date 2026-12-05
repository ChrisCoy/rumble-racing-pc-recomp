#include "rr/engine/graphics/obf.h"

#include <algorithm>
#include <cstring>

namespace rr::engine {
namespace {

template <class T> T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof(T)); // little-endian host
    return v;
}

struct Parser {
    const uint8_t* d;
    size_t size;
    size_t p;
    ObfModel* out;
    std::string err;

    bool need(size_t pos, size_t n) const { return pos <= size && n <= size - pos; }

    // Scan one item's geometry range [begin_w, end_w) (32-bit word indices into the block) for VIF batches.
    static void scan_geometry(const uint8_t* blk, size_t words, size_t begin_w, size_t end_w, ObfItem& item) {
        auto w = [&](size_t i) { return rd<uint32_t>(blk + i * 4); };
        auto cmd = [&](uint32_t c) { return (c >> 24) & 0x7F; };
        auto num = [&](uint32_t c) { return (c >> 16) & 0xFF; };
        end_w = std::min(end_w, words);
        for (size_t i = begin_w; i + 1 < end_w;) {
            const uint32_t c = w(i);
            if (cmd(c) == 0x78) { // UNPACK V3-32
                const size_t n = num(c);
                const size_t j = i + 1 + 3 * n + 2; // + STMASK, mask
                if (n >= 3 && j < end_w) {
                    // Format A: positions | ST | RGBA8
                    const size_t k = j + 1 + 2 * n;
                    if (cmd(w(j)) == 0x74 && num(w(j)) == n && k < end_w && cmd(w(k)) == 0x6E && num(w(k)) == n &&
                        k + 1 + n <= end_w) {
                        ObfStrip s;
                        s.first = uint32_t(item.verts.size());
                        s.count = uint32_t(n);
                        for (size_t v = 0; v < n; ++v) {
                            ObfVertex o;
                            const uint8_t* pp = blk + (i + 1 + 3 * v) * 4;
                            const uint8_t* st = blk + (j + 1 + 2 * v) * 4;
                            const uint8_t* cc = blk + (k + 1 + v) * 4;
                            o.x = rd<float>(pp); o.y = rd<float>(pp + 4); o.z = rd<float>(pp + 8);
                            o.s = rd<float>(st); o.t = rd<float>(st + 4);
                            o.r = cc[0]; o.g = cc[1]; o.b = cc[2]; o.a = cc[3];
                            item.verts.push_back(o);
                        }
                        item.strips.push_back(s);
                        i = k + 1 + n;
                        continue;
                    }
                    // Format B: normals | positions | ST | V4-32 x1
                    if (cmd(w(j)) == 0x78 && num(w(j)) == n) {
                        const size_t s2 = j + 1 + 3 * n + 2;
                        const size_t after = s2 + 1 + 2 * n; // a per-batch V4-32 vector may follow (it leads the next batch)
                        if (s2 < end_w && cmd(w(s2)) == 0x74 && num(w(s2)) == n && after <= end_w) {
                            ObfStrip s;
                            s.first = uint32_t(item.verts.size());
                            s.count = uint32_t(n);
                            s.lit = true;
                            for (size_t v = 0; v < n; ++v) {
                                ObfVertex o;
                                const uint8_t* nn = blk + (i + 1 + 3 * v) * 4;
                                const uint8_t* pp = blk + (j + 1 + 3 * v) * 4;
                                const uint8_t* st = blk + (s2 + 1 + 2 * v) * 4;
                                o.nx = rd<float>(nn); o.ny = rd<float>(nn + 4); o.nz = rd<float>(nn + 8);
                                o.x = rd<float>(pp); o.y = rd<float>(pp + 4); o.z = rd<float>(pp + 8);
                                o.s = rd<float>(st); o.t = rd<float>(st + 4);
                                item.verts.push_back(o);
                            }
                            item.strips.push_back(s);
                            i = after;
                            continue;
                        }
                    }
                }
            }
            ++i;
        }
    }

    // Returns the number of nodes built (this one + descendants), or 0 on error.
    int parse_node(int32_t parent) {
        // chunk1: [tag,size][ObfHeader 0x60]
        if (!need(p, 8 + 0x60)) { err = "obf: truncated node header"; return 0; }
        const uint8_t* h = d + p + 8;
        p += 8 + 0x60;
        const size_t index = out->nodes.size();
        out->nodes.emplace_back();
        {
            ObfNode& n = out->nodes[index];
            n.child_count = rd<int16_t>(h);
            for (int i = 0; i < 4; ++i) n.sphere[i] = rd<float>(h + 0x48 + 4 * i);
            n.flags = h[0x5F];
            n.parent = parent;
        }
        const int child_count = rd<int16_t>(h);
        const int item_count = rd<int16_t>(h + 2);
        const int32_t block_words = rd<int32_t>(h + 4);
        if (child_count < 0 || item_count < 0 || block_words < 0) { err = "obf: negative counts"; return 0; }

        // chunk2: [tag,size][item offsets]
        if (!need(p, 8)) { err = "obf: truncated item list"; return 0; }
        const size_t list_size = rd<uint32_t>(d + p + 4);
        const size_t list_at = p + 8;
        if (!need(list_at, list_size) || size_t(item_count) * 4 > list_size) { err = "obf: bad item list"; return 0; }
        const size_t n_items = size_t(item_count);
        std::vector<int32_t> offs(n_items);
        for (int i = 0; i < item_count; ++i) offs[size_t(i)] = rd<int32_t>(d + list_at + size_t(i) * 4);
        p = list_at + list_size;

        // chunk3: [tag,size][item block]
        if (!need(p, 8)) { err = "obf: truncated item block"; return 0; }
        const size_t blk_at = p + 8;
        const size_t blk_bytes = size_t(block_words) * 4;
        if (!need(blk_at, blk_bytes)) { err = "obf: item block out of range"; return 0; }
        p = blk_at + blk_bytes;

        if (item_count > 0) {
            std::vector<size_t> order(n_items);
            for (size_t i = 0; i < order.size(); ++i) order[i] = i;
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return offs[a] < offs[b]; });
            std::vector<ObfItem> items(n_items);
            for (size_t oi = 0; oi < order.size(); ++oi) {
                const size_t it = order[oi];
                const int32_t off = offs[it];
                if (off < 0 || size_t(off) * 4 + 0x40 > blk_bytes) { err = "obf: item offset out of range"; return 0; }
                const uint8_t* m = d + blk_at + size_t(off) * 4;
                ObfItem& item = items[it];
                item.texture_key = rd<uint32_t>(m);
                item.texture_ref = rd<int32_t>(m + 0x10);
                item.prmode = rd<uint32_t>(m + 0x20);
                const size_t begin_w = size_t(off) + 0x10;
                const size_t end_w = oi + 1 < order.size() ? size_t(offs[order[oi + 1]]) : size_t(block_words);
                scan_geometry(d + blk_at, size_t(block_words), begin_w, end_w, item);
            }
            out->nodes[index].items = std::move(items);
        }

        int total = 1;
        for (int c = 0; c < child_count; ++c) {
            const int n = parse_node(int32_t(index));
            if (n == 0) return 0;
            total += n;
        }
        return total;
    }
};

} // namespace

size_t ObfModel::vertex_count() const {
    size_t n = 0;
    for (const auto& nd : nodes) for (const auto& it : nd.items) n += it.verts.size();
    return n;
}
size_t ObfModel::triangle_count() const {
    size_t n = 0;
    for (const auto& nd : nodes)
        for (const auto& it : nd.items)
            for (const auto& s : it.strips) n += s.count - 2;
    return n;
}

bool obf_parse(const uint8_t* data, size_t size, ObfModel& out, std::string* err) {
    out = ObfModel{};
    if (size < 0x18 || std::memcmp(data, "OBF ", 4) != 0) {
        if (err) *err = "obf: bad magic";
        return false;
    }
    const int count = rd<int16_t>(data + 0x10);
    if (count <= 0) {
        if (err) *err = "obf: no nodes";
        return false;
    }
    out.nodes.reserve(size_t(count));
    Parser ps{data, size, 0x18, &out, {}};
    const int built = ps.parse_node(-1);
    if (built == 0) {
        if (err) *err = ps.err;
        return false;
    }
    if (built != count) {
        if (err) *err = "obf: node count mismatch";
        return false;
    }
    return true;
}

} // namespace rr::engine
