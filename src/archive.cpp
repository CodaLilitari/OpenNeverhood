#include "onh/archive.hpp"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
extern "C" {
#include "blast.h"
}

namespace onh {
namespace {
constexpr std::size_t max_record = 128u * 1024u * 1024u;

void require(bool valid, const char *why) {
    if (!valid) throw std::runtime_error(why);
}

void span(const Bytes &data, std::size_t start, std::size_t count) {
    require(start <= data.size() && count <= data.size() - start, "truncated resource");
}

Bytes slice(const Bytes &data, std::size_t start, std::size_t count) {
    span(data, start, count);
    return Bytes(data.begin() + start, data.begin() + start + count);
}

Bytes range(const std::filesystem::path &path, std::uint32_t start, std::size_t len) {
    require(len <= max_record, "oversize resource");
    std::ifstream file(path, std::ios::binary);
    Bytes bytes(len);
    file.seekg(start);
    require(static_cast<bool>(file.read(reinterpret_cast<char *>(bytes.data()), len)),
            "cannot read bank");
    return bytes;
}

struct Output { Bytes data; std::size_t used{}; };
unsigned no_more(void *, unsigned char **) { return 0; }
int emit(void *context, unsigned char *p, unsigned n) {
    auto &out = *static_cast<Output *>(context);
    if (n > out.data.size() - out.used) return 1;
    std::memcpy(out.data.data() + out.used, p, n);
    out.used += n;
    return 0;
}

void prepare(Raster &image) {
    auto n = std::size_t(image.w) * image.h;
    require(n <= 16u * 1024u * 1024u, "oversize raster");
    image.indices.assign(n, 0);
    image.opacity.assign(n, 0);
}

void runs(Raster &image, const Bytes &data, std::size_t pos) {
    for (unsigned y = 0; y < image.h;) {
        unsigned group = u16(data, pos);
        unsigned count = u16(data, pos + 2);
        pos += 4;
        if (group == 0) break;
        require(group <= image.h - y, "run outside height");
        unsigned end = y + group;
        for (; y < end; ++y) {
            for (unsigned j = 0; j != count; ++j) {
                unsigned x = u16(data, pos);
                unsigned length = u16(data, pos + 2);
                pos += 4;
                require(x + length <= image.w, "run outside width");
                span(data, pos, length);
                auto dst = std::size_t(y) * image.w + x;
                std::copy_n(data.begin() + pos, length, image.indices.begin() + dst);
                std::fill_n(image.opacity.begin() + dst, length, 255);
                pos += length;
            }
        }
    }
}
}

std::uint16_t u16(const Bytes &d, std::size_t p) {
    span(d, p, 2);
    return std::uint16_t(d[p] | (unsigned(d[p+1]) << 8));
}

std::uint32_t u32(const Bytes &d, std::size_t p) {
    span(d, p, 4);
    return u16(d,p) | (std::uint32_t(u16(d,p+2)) << 16);
}

void Archive::mount(const std::filesystem::path &path) {
    auto header = range(path, 0, 16);
    auto length = u32(header, 8), count = u32(header, 12);
    require(u32(header, 0) == 0x02004940 && u16(header, 4) == 7, "wrong BLB signature");
    require(length == std::filesystem::file_size(path) && count <= 65535, "bad BLB size/count");
    const auto ext = u16(header, 6);
    const auto first = 16u + 24u * count + ext;
    require(first <= length, "invalid bank header length");
    auto directory = range(path, 16, first - 16);
    std::vector<Entry> entries;
    for (unsigned i = 0; i < count; i++) {
        auto pos = count * 4u + i * 20u;
        Entry e{u32(directory, 4*i), u32(directory, pos+4), u32(directory, pos+8),
                u32(directory, pos+12), u32(directory, pos+16), u16(directory, pos+2),
                directory[pos], directory[pos+1], files_.size()};
        require(e.extra <= ext, "extended record out of range");
        if (e.extra) e.extra_byte = directory[count * 24 + e.extra - 1];
        if (e.mode != 101) {
            require(e.offset >= first && e.offset <= length && e.packed <= length - e.offset,
                    "data outside bank");
            require(e.mode == 1 || e.mode == 3, "unknown storage mode");
            require(e.mode != 1 || e.size == e.packed, "incorrect stored size");
        }
        entries.push_back(e);
    }
    files_.push_back(path);
    for (auto &e : entries) {
        auto p = index_.find(e.id);
        if (p == index_.end() || records_[p->second].timestamp < e.timestamp)
            index_[e.id] = records_.size();
        records_.push_back(e);
    }
}

void Archive::load_game(const std::filesystem::path &dir) {
    for (const char *bank : {"A", "C", "HD", "I", "M", "S", "T"})
        mount(dir / (std::string(bank) + ".BLB"));
}

const Entry *Archive::find(std::uint32_t id) const {
    auto it = index_.find(id);
    return it == index_.end() ? nullptr : &records_[it->second];
}

const Entry &Archive::resolve(std::uint32_t id) const {
    std::set<std::uint32_t> seen;
    for (;;) {
        auto e = find(id);
        require(e != nullptr, "unknown resource");
        if (e->mode != 101) return *e;
        require(seen.insert(id).second, "redirect loop");
        id = e->packed;
    }
}

Bytes sound_pcm(const Bytes &payload, const Entry &entry) {
    require((entry.type == 7 || entry.type == 8) && entry.extra && !payload.empty(),
            "missing sound format or data");
    const auto shift = entry.extra_byte;
    if (shift == 255) {
        require((payload.size() & 1) == 0, "short PCM sample");
        return payload;
    }
    require(shift <= 8 && payload.size() <= max_record / 2, "unsupported sound encoding");
    Bytes pcm(payload.size() * 2);
    unsigned level = 0;
    for (std::size_t i = 0; i != payload.size(); ++i) {
        const unsigned delta = (unsigned(payload[i]) ^ 128u) - 128u;
        // The game integrates signed byte deltas with 16-bit wrap, starting at zero per resource.
        level = (level + (delta << shift)) & 65535u;
        pcm[i * 2] = std::uint8_t(level);
        pcm[i * 2 + 1] = std::uint8_t(level >> 8);
    }
    return pcm;
}

Bytes Archive::read(const Entry &e) const {
    if (e.mode == 101) return read(resolve(e.id));
    auto raw = range(file(e), e.offset, e.packed);
    if (e.mode == 1) return raw;
    require(e.mode == 3 && e.size <= max_record, "unknown or oversize payload");
    Output buffer{Bytes(e.size)};
    unsigned char *input = raw.data();
    unsigned remaining = e.packed;
    // blast constructs shared decoding tables on first use.
    static std::mutex tables;
    std::lock_guard<std::mutex> guard(tables);
    int status = blast(no_more, nullptr, emit, &buffer, &remaining, &input);
    require(status == 0 && buffer.used == e.size, "DCL size or bitstream mismatch");
    return std::move(buffer.data);
}

Raster bitmap(const Bytes &data) {
    Raster result;
    unsigned flags = u16(data, 0);
    std::size_t p = 2;
    if (flags & 2) {
        result.w = u16(data, p);
        result.h = u16(data, p + 2);
        p += 4;
    }
    if (flags & 4) {
        result.x = static_cast<int16_t>(u16(data, p));
        result.y = static_cast<int16_t>(u16(data, p + 2));
        p += 4;
    }
    if (flags & 8) {
        result.colors = slice(data, p, 1024);
        p += 1024;
    }
    if (!(flags & 16)) return result;
    prepare(result);
    if (flags & 1) runs(result, data, p);
    else {
        const unsigned stride = (result.w + 3u) & ~3u;
        span(data, p, std::size_t(stride) * result.h);
        for (unsigned y = 0; y < result.h; ++y)
            std::copy_n(data.begin() + p + y * stride, result.w, result.indices.begin() + y * result.w);
        std::fill(result.opacity.begin(), result.opacity.end(), 255);
    }
    return result;
}

std::vector<Raster> animation(const Bytes &data) {
    std::vector<Raster> frames;
    const auto clips = u16(data, 0), descriptors = u16(data, 2);
    const auto pixels = u32(data, 4), palette = u32(data, 8);
    span(data, 12, clips * 8u);
    size_t allocated = 0;
    for (unsigned c = 0; c < clips; ++c) {
        const auto directory = 12u + c * 8u;
        const auto key = u32(data, directory);
        auto count = u16(data, directory+4);
        auto pos = std::size_t(descriptors) + u16(data, directory+6);
        span(data, pos, count * 32u);
        require(frames.size() + count <= 65535, "too many frames");
        for (unsigned i = 0; i != count; ++i, pos += 32) {
            Raster r;
            r.clip = key;
            r.event = u32(data, pos);
            r.duration = u16(data, pos+4);
            r.x = int16_t(u16(data, pos+6));
            r.y = int16_t(u16(data, pos+8));
            r.w = u16(data, pos+10);
            r.h = u16(data, pos+12);
            r.dx = int16_t(u16(data, pos+14));
            r.dy = int16_t(u16(data, pos+16));
            allocated += std::size_t(r.w) * r.h;
            require(allocated <= max_record / 2, "oversize animation");
            if (palette) r.colors = slice(data, palette, 1024);
            prepare(r);
            if (r.w && r.h) runs(r, data, std::size_t(pixels) + u32(data, pos+28));
            frames.push_back(std::move(r));
        }
    }
    return frames;
}
}
