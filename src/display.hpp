#pragma once
// Shared by the game presenter and the owner's local pack verifier.
#include <SDL.h>
#include <SDL_image.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace onh::display {
namespace fs = std::filesystem;
using U32 = std::uint32_t;
using U64 = std::uint64_t;
using Byte = std::uint8_t;

inline unsigned read_le(std::istream &s, int bytes) {
    unsigned value = 0;
    for (int i = 0; i != bytes; ++i) {
        int x = s.get();
        if (x < 0) throw std::runtime_error("Truncated HD metadata");
        value |= unsigned(x) << (8*i);
    }
    return value;
}
inline std::string read_text(std::istream &f, unsigned count) {
    std::string value(count, '\0');
    if (!f.read(value.data(), count)) throw std::runtime_error("Truncated record");
    return value;
}
inline U32 rgb(int r, int g, int b) {
    return 0xff000000u | U32(r) << 16 | U32(g) << 8 | U32(b);
}
inline U32 from_palette(U32 entry) {
    return rgb(entry & 255, (entry >> 8) & 255, (entry >> 16) & 255);
}
inline U32 mix(U32 a, U32 b, unsigned amount) {
    auto blend = [=](int shift) {
        return (int(((a >> shift)&255) * (255-amount) + ((b >> shift)&255)*amount) + 127)/255;
    };
    return rgb(blend(16), blend(8), blend(0));
}

struct Picture {
    int w{}, h{};
    std::vector<U32> pixels;
    bool decode(SDL_RWops *src, int width, int height) {
        if (!src) return false;
        using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
        Surface image(IMG_Load_RW(src, 1), SDL_FreeSurface);
        if (!image || image->w != width || image->h != height) return false;
        Surface packed(SDL_ConvertSurfaceFormat(image.get(), SDL_PIXELFORMAT_ARGB8888, 0),
                       SDL_FreeSurface);
        if (!packed) return false;
        w = width; h = height;
        pixels.resize(size_t(w) * h);
        for (int y = 0; y < h; ++y)
            std::memcpy(pixels.data() + y*w, static_cast<Byte *>(packed->pixels) + y*packed->pitch, w*4);
        return true;
    }
};

struct View {
    const Byte *px;
    int pitch, w, h;
    U32 *output;
    const U32 *palette;
    U32 *row(int y) const { return output + (2*w)*y; }
    Byte at(int x, int y) const { return px[y*pitch+x]; }
    void original() const {
        std::array<U32,256> table{};
        for (int i = 0; i < 256; ++i) table[i] = from_palette(palette[i]);
        for (int y = 0; y < h; ++y) {
            auto top = row(2*y);
            for (int x=0; x<w; ++x) top[2*x] = top[2*x+1] = table[at(x,y)];
            std::memcpy(row(2*y+1), top, w*8);
        }
    }
};

/* The restoration tool uses independent MJPEG packets. Parse RIFF chunks once,
 * seek straight to a requested frame and leave PCM playback to the game. */
class Avi {
    struct Packet { std::streamoff pos; unsigned size; };
    std::ifstream file;
    std::vector<Packet> frames;
    std::vector<unsigned> continuations;
    std::vector<Byte> buffer;
    void visit(std::streamoff end, unsigned depth, bool media) {
        if (depth > 4) throw std::runtime_error("Nested AVI chunk");
        while (file && file.tellg() >= 0 && std::streamoff(file.tellg()) + 8 <= end) {
            auto type = read_text(file,4);
            auto size = read_le(file,4);
            std::streamoff start = file.tellg();
            if (start+size > end) throw std::runtime_error("Invalid AVI chunk");
            if (type == "LIST" && size >= 4) {
                auto kind = read_text(file,4);
                if (kind == "movi" || kind == "rec ")
                    visit(start+size, depth+1, true);
            } else if (media && (type == "00dc" || type == "00db") && size) {
                if (size > 16*1024*1024 || frames.size() >= 20000)
                    throw std::runtime_error("Invalid MJPEG packet");
                frames.push_back({start, size});
            }
            file.seekg(start+size+(size&1));
        }
    }
public:
    explicit Avi(const fs::path &path) : file(path, std::ios::binary) {
        // FFmpeg splits a large OpenDML movie into an AVI form followed by
        // one or more AVIX forms. Each form owns its own movi list.
        if (!file) throw std::runtime_error("Cannot open AVI");
        auto length = fs::file_size(path);
        U64 position = 0;
        while (position < length) {
            file.seekg(std::streamoff(position));
            if (read_text(file,4) != "RIFF") throw std::runtime_error("Expected RIFF");
            auto size = read_le(file,4);
            const auto end = position + 8 + size;
            if (size < 4 || end > length || read_text(file,4) != (position ? "AVIX" : "AVI "))
                throw std::runtime_error("Incomplete AVI form");
            if (position) continuations.push_back(unsigned(frames.size()));
            visit(std::streamoff(end), 0, false);
            position = end + (size & 1u);
        }
        if (frames.empty()) throw std::runtime_error("Empty AVI");
    }
    const std::vector<unsigned> &splits() const { return continuations; }
    size_t count() const { return frames.size(); }
    bool frame(unsigned index, int w, int h, Picture &p) {
        if (index >= frames.size()) return false;
        auto packet = frames[index];
        file.clear();
        file.seekg(packet.pos);
        buffer.resize(packet.size);
        if (!file.read(reinterpret_cast<char *>(buffer.data()), packet.size)) return false;
        return p.decode(SDL_RWFromConstMem(buffer.data(), int(buffer.size())), w, h);
    }
};

struct Clip {
    struct Plane {
        unsigned index;
        std::vector<Byte> ids;
    };
    std::unique_ptr<Avi> film;
    std::deque<Plane> history;
    std::string key;
    int w{}, h{}, decoded{-1};
    Picture high;
    bool bad_packet{};
    void queue(unsigned index, const Byte *indices) {
        if (history.size() == 3) history.pop_front();
        history.push_back({index, std::vector<Byte>(indices, indices + w*h)});
    }

    int last_x{}, last_y{}, last_scale{};

    template<class Prepare> bool draw(const View &v, Prepare prepare) {
        if (!film) return false;
        double best = 0.0;
        const Plane *choice = nullptr;
        int ox=0, oy=0, factor=0;
        auto trial = [&](const Plane &p, int scale, int x0, int y0) {
            if (!scale) return;
            int visible_w = std::min(v.w,x0+w*scale)-std::max(x0,0);
            int visible_h = std::min(v.h,y0+h*scale)-std::max(y0,0);
            if (visible_w*2 < w*scale || visible_h*2 < h*scale) return;
            unsigned checked=0, agree=0, varied=0;
            for (int y=3; y<h; y+=9) for (int x=3; x<w; x+=11) {
                int dx=x0+x*scale, dy=y0+y*scale;
                if (dx<0 || dx>=v.w || dy<0 || dy>=v.h) continue;
                auto k = p.ids[y*w+x];
                ++checked;
                if (k == v.at(dx,dy)) ++agree;
                if (k != p.ids[0]) ++varied;
            }
            if (checked && varied && double(agree)/checked > best) {
                best=double(agree)/checked; ox=x0; oy=y0; factor=scale; choice=&p;
            }
        };
        for (auto i=history.rbegin(); i!=history.rend(); ++i) {
            trial(*i,last_scale,last_x,last_y);
            for (int scale : {2,1}) {
                trial(*i,scale,(v.w-w*scale)/2,(v.h-h*scale)/2);
                trial(*i,scale,(v.w-w*scale)/2,0);
            }
            if (best == 1.0) break;
        }
        // A movie can also play within an object or be wider than the room.
        // Use a short, varied horizontal run to propose its origin, then
        // require agreement across the entire visible image.
        if (best < 0.80) {
            unsigned budget = 36;
            for (auto i=history.rbegin(); i!=history.rend() && best<0.80 && budget; ++i) {
                int strongest=0, sx=0, sy=0;
                for (int y=h/5; y<h-h/5; y+=5) for (int x=w/5; x+8<w-w/5; x+=7) {
                    auto a = i->ids.data()+y*w+x;
                    int sum=0;
                    for (int k=1;k<8;++k) sum+=std::abs(int(a[k])-a[k-1]);
                    if (sum>strongest) { strongest=sum; sx=x; sy=y; }
                }
                if (strongest<16) continue;
                auto a = i->ids.data()+sy*w+sx;
                for (int y=0;y<v.h && budget && best<0.80;++y) {
                    auto row=v.px+y*v.pitch;
                    for (int x=0;x+8<=v.w && budget && best<0.80;++x) {
                        if (row[x]!=a[0]) continue;
                        for (int scale : {1,2}) {
                            if (x+8*scale>v.w || !budget) continue;
                            int k=1;
                            while (k<8 && row[x+k*scale]==a[k]) ++k;
                            if (k==8) {
                                --budget;
                                trial(*i,scale,x-sx*scale,y-sy*scale);
                            }
                        }
                    }
                }
            }
        }
        if (!choice || best < 0.80) return false;
        last_scale=factor; last_x=ox; last_y=oy;
        if (decoded != int(choice->index)) {
            if (!film->frame(choice->index, w*4, h*4, high)) {
                bad_packet = true;
                film.reset();
                return false;
            }
            decoded = int(choice->index);
        }
        // Wait for a confirmed match and a decoded packet before painting
        // anything. A small inset has a separate interactive background.
        prepare(ox>0 || oy>0 || ox+w*factor<v.w || oy+h*factor<v.h);
        for (int y=std::max(0,-oy); y<std::min(h*factor,v.h-oy); ++y)
          for (int x=std::max(0,-ox); x<std::min(w*factor,v.w-ox); ++x) {
            if (v.at(x+ox,y+oy) != choice->ids[(y/factor)*w+x/factor]) continue;
            for (int k=0;k<2;++k) {
                U32 *dst = v.row((oy+y)*2+k)+(ox+x)*2;
                const U32 *src = &high.pixels[(y*2+k)*(2/factor)*high.w + x*(4/factor)];
                dst[0] = src[0]; dst[1] = src[2/factor];
            }
        }
        return true;
    }
};
} // namespace onh::display
