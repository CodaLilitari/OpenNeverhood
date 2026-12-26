/* HD presentation is deliberately downstream of game logic. Original pixel
 * indices decide occlusion, the engine owns animation and movie time, and the
 * presenter writes only its own 2x buffer. */
#include "presenter.hpp"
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
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
using U32 = std::uint32_t;
using U64 = std::uint64_t;
using Byte = std::uint8_t;

static unsigned read_le(std::istream &s, int bytes) {
    unsigned value = 0;
    for (int i = 0; i != bytes; ++i) {
        int x = s.get();
        if (x < 0) throw std::runtime_error("Truncated HD metadata");
        value |= unsigned(x) << (8*i);
    }
    return value;
}
static std::string read_text(std::istream &f, unsigned count) {
    std::string value(count, '\0');
    if (!f.read(value.data(), count)) throw std::runtime_error("Truncated record");
    return value;
}
static U32 rgb(int r, int g, int b) {
    return 0xff000000u | U32(r) << 16 | U32(g) << 8 | U32(b);
}
static U32 from_palette(U32 entry) {
    return rgb(entry & 255, (entry >> 8) & 255, (entry >> 16) & 255);
}
static U32 mix(U32 a, U32 b, unsigned amount) {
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
        if (!file || read_text(file,4) != "RIFF") throw std::runtime_error("Expected AVI");
        auto n = read_le(file,4);
        if (read_text(file,4) != "AVI " || std::uint64_t(n)+8 > fs::file_size(path))
            throw std::runtime_error("Incomplete AVI");
        visit(std::streamoff(n)+8, 0, false);
    }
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
    void queue(unsigned index, const Byte *indices) {
        if (history.size() == 3) history.pop_front();
        history.push_back({index, std::vector<Byte>(indices, indices + w*h)});
    }

    bool draw(const View &v) {
        if (!film) return false;
        double best = 0.0;
        const Plane *choice = nullptr;
        int ox=0, oy=0, factor=0;
        for (auto i=history.rbegin(); i!=history.rend(); ++i) {
            for (int scale : {2,1}) {
                if (w*scale > v.w || h*scale > v.h) continue;
                for (int y0 : {(v.h-h*scale)/2,0}) {
                    int x0 = (v.w-w*scale)/2;
                    unsigned checked=0, agree=0, varied=0;
                    for (int y=3; y<h; y+=11) for (int x=3; x<w; x+=13) {
                        auto k = i->ids[y*w+x];
                        ++checked;
                        if (k == v.at(x0+x*scale,y0+y*scale)) ++agree;
                        if (k != i->ids[0]) ++varied;
                    }
                    if (checked && varied && double(agree)/checked > best) {
                        best=double(agree)/checked; ox=x0; oy=y0; factor=scale; choice=&*i;
                    }
                }
            }
        }
        if (!choice || best < 0.80) return false;
        if (decoded != int(choice->index)) {
            if (!film->frame(choice->index, w*4, h*4, high)) return false;
            decoded = int(choice->index);
        }
        for (int y=0; y<h*factor; ++y) for (int x=0; x<w*factor; ++x) {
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

struct Texture {
    std::vector<Byte> indices, coverage, mixed, edge;
    bool keyed{};
    std::array<Byte, 1024> palette{};
    Picture picture;
    unsigned seen{};
};

struct Art {
    std::string name;
    int w{}, h{};
    U64 offset{};
    unsigned markers{};
    bool fixed{}, failed{};
    std::unique_ptr<Texture> tex;
    int area() const { return w*h; }
    bool load(const fs::path &root, std::ifstream &src, unsigned time) {
        if (failed) return false;
        if (tex) { tex->seen = time; return true; }
        auto a = std::make_unique<Texture>();
        src.clear();
        src.seekg(std::streamoff(offset));
        if (fixed) src.read(reinterpret_cast<char *>(a->palette.data()), 1024);
        a->indices.resize(area()); a->coverage.resize(area());
        src.read(reinterpret_cast<char *>(a->indices.data()), area());
        src.read(reinterpret_cast<char *>(a->coverage.data()), area());
        if (!src) { failed=true; return false; }
        auto file = root / "graphics" / "2x" / (name + (fixed ? ".png" : ".idx"));
        if (fixed) {
            if (!a->picture.decode(SDL_RWFromFile(file.string().c_str(), "rb"), 2*w, 2*h)) {
                failed = true;
                return false;
            }
        } else {
            a->mixed.resize(size_t(area()) * 16);
            std::ifstream raw(file, std::ios::binary);
            if (!raw.read(reinterpret_cast<char *>(a->mixed.data()), a->mixed.size())) {
                failed=true; return false;
            }
        }
        tex = std::move(a);
        tex->seen = time;
        return true;
    }
};

struct Candidate {
    unsigned id;
    int x,y,orient;
    bool operator<(const Candidate &other) const {
        return std::tie(id,x,y,orient) < std::tie(other.id,other.x,other.y,other.orient);
    }
};

struct Marker {
    U64 tag;
    unsigned art;
    int x,y,mirror,next;
};

constexpr int Bits = 18;
constexpr int Buckets = 1 << Bits;
static int bucket(U64 key) { return int((key * 0x9e3779b97f4a7c15ULL) >> (64-Bits)); }

static U32 correct(U32 enhanced, const Byte *original, U32 current) {
    // Local detail follows the active palette during room fades.
    auto channel = [&](int i) {
        int src = original[i];
        int active = (current >> (i*8)) & 255;
        int gain = ((enhanced >> (16-i*8)) & 255) - src;
        if (active + 5 < src && src > 0) gain = (gain * active)/src;
        if (!active && src > 8) return 0;
        return std::clamp(active + gain, 0, 255);
    };
    return rgb(channel(0),channel(1),channel(2));
}

class Scene {
    std::vector<Art> art;
    std::vector<int> buckets = std::vector<int>(Buckets, -1);
    std::vector<Marker> marks;
    std::ifstream source;
    std::vector<unsigned> loaded;
    void marker(U64 key, unsigned id, int x, int y, int mirror) {
        int bin = bucket(key);
        marks.push_back({key,id,x,y,mirror,buckets[bin]});
        buckets[bin] = int(marks.size()-1);
    }

    std::vector<Byte> claimed;
    struct Match {
        Candidate c;
        int hit, total;
    };
    Match score(const Candidate &c, const View &v) const {
        const Art &r = art[c.id];
        const auto &a = *r.tex;
        int checked=0, hits=0;
        // Similar animation poses can share most of their placement markers.
        // Count all visible samples for sprites, including those close to an edge.
        int sx = r.area() > 90000 ? std::max(1,r.w/67) : 1;
        int sy = r.area() > 90000 ? std::max(1,r.h/47) : 1;
        for (int y=std::max(0,-c.y); y<std::min(r.h,v.h-c.y); y+=sy) {
            for (int x=std::max(0,-c.x); x<std::min(r.w,v.w-c.x); x+=sx) {
                auto t = y*r.w+(c.orient ? r.w-1-x : x);
                if (!a.coverage[t] || !a.indices[t]) continue;
                ++checked;
                if (v.at(c.x+x,c.y+y) == a.indices[t]) ++hits;
            }
        }
        return {c,hits,checked};
    }

    template<class F> void spans(const Candidate &c, const View &v, F action) const {
        const Art &r = art[c.id];
        const auto &a = *r.tex;
        for (int y=std::max(0,-c.y); y<std::min(r.h,v.h-c.y); ++y)
            for (int x=std::max(0,-c.x); x<std::min(r.w,v.w-c.x); ++x) {
                auto i = y*r.w+(c.orient ? r.w-1-x : x);
                if (a.coverage[i] && a.indices[i] && v.at(c.x+x,c.y+y)==a.indices[i])
                    action((y+c.y)*v.w+(x+c.x));
            }
    }

    // A sprite can contain key colours that the room replaces at runtime.
    // Build a mask around those slots before applying the model's RGB residual.
    static void key_mask(Art &r) {
        auto &t = *r.tex;
        if (!r.fixed || t.keyed) return;
        t.keyed = true;
        std::array<bool,256> slot{};
        bool used = false;
        for (int i=0;i<256;++i) {
            const auto *p = t.palette.data()+4*i;
            if ((p[0]==0 && p[1]==255 && p[2]==0) ||
                (p[0]==255 && p[1]==0 && p[2]==255)) {
                slot[i] = true;
                used = true;
            }
        }
        if (!used) return;
        for (int i=0; i<r.area(); ++i) {
            if (!t.coverage[i] || !slot[t.indices[i]]) continue;
            if (t.edge.empty()) t.edge.resize(r.area());
            int x=i%r.w, y=i/r.w;
            for (int yy=std::max(0,y-2); yy<std::min(r.h,y+3); ++yy)
                for (int xx=std::max(0,x-2); xx<std::min(r.w,x+3); ++xx)
                    t.edge[yy*r.w+xx]=1;
        }
    }
    void paint(const Candidate &c, const View &v) const {
        const auto &r = art[c.id];
        const auto &a = *r.tex;
        int left = std::max(0,-c.x), right = std::min(r.w,v.w-c.x);
        for (int y=std::max(0,-c.y); y<std::min(r.h,v.h-c.y); y++) {
            for (int x=left; x<right; ++x) {
                int ix = c.orient ? r.w-1-x : x;
                int index = y*r.w+ix;
                Byte id = a.indices[index];
                if (!a.coverage[index] || id != v.at(c.x+x,c.y+y)) continue;
                if (!a.edge.empty() && a.edge[index]) continue;
                for (int k=0; k<2; ++k) {
                    U32 *dst = v.row((c.y+y)*2+k)+2*(c.x+x);
                    for (int j=0; j<2; j++) {
                        int at = (y*2+k)*2*r.w+2*ix+(c.orient ? 1-j : j);
                        U32 color;
                        unsigned alpha;
                        if (r.fixed) {
                            auto s = a.picture.pixels[at];
                            alpha = s>>24;
                            color = correct(s, a.palette.data()+4*id, v.palette[id]);
                        } else {
                            const Byte *data = a.mixed.data()+4*at;
                            alpha = data[3];
                            color = mix(from_palette(v.palette[data[0]]),
                                        from_palette(v.palette[data[1]]),data[2]);
                        }
                        dst[j] = alpha == 255 ? color : mix(dst[j], color, alpha);
                    }
                }
            }
        }
    }

public:
    void open(const fs::path &root) {
        auto dir = root/"graphics";
        std::ifstream in(dir/"placements.bin", std::ios::binary);
        source.open(dir/"raster.bin", std::ios::binary);
        if (!in || !source) {
            std::cerr << "[OpenNeverhood] No graphics index, using retail artwork\n";
            return;
        }
        if (read_text(in,4) != "ONHP" || read_le(in,4) != 1)
            throw std::runtime_error("Unexpected placement data format");
        while (in.peek() != EOF) {
            if (art.size() >= 65535) throw std::runtime_error("Too many textures");
            unsigned id = unsigned(art.size());
            Art item;
            item.w = int(read_le(in,2)); item.h = int(read_le(in,2));
            U64 lo = read_le(in,4), hi = read_le(in,4);
            item.offset = lo | hi<<32;
            item.fixed = read_le(in,2) == 1024;
            unsigned len = read_le(in,1);
            item.markers = read_le(in,1);
            item.name = read_text(in, len);
            if (item.w < 8 || item.w > 2048 || !item.h || item.h > 1024 ||
                item.markers > 32 || !len || len > 64 ||
                item.name.find_first_not_of("0123456789ABCDEFHISTM-") != std::string::npos)
                throw std::runtime_error("Invalid raster placement");
            for (unsigned i=0; i<item.markers; ++i) {
                int x = int(read_le(in,2)), y = int(read_le(in,2));
                if (x+8>item.w || y>=item.h) throw std::runtime_error("Invalid marker");
                auto tag = read_text(in,8);
                U64 normal=0, backwards=0;
                for (int j=0; j<8; ++j) {
                    normal = normal<<8 | Byte(tag[j]);
                    backwards = backwards<<8 | Byte(tag[7-j]);
                }
                marker(normal,id,x,y,0);
                if (normal != backwards) marker(backwards,id,item.w-8-x,y,1);
            }
            art.push_back(std::move(item));
        }
        std::cerr << "[OpenNeverhood] " << art.size() << " indexed textures\n";
    }

    unsigned draw(const fs::path &root, const View &v, unsigned frame, bool trace) {
        if (art.empty()) return 0;
        std::map<Candidate, unsigned> votes;
        unsigned matches = 0;
        for (int y=0; y<v.h; ++y) {
            U64 tag = 0;
            for (int x=0; x<v.w; ++x) {
                tag = (tag<<8) | v.at(x,y);
                if (x < 7 || !tag) continue;
                int i = buckets[bucket(tag)], traversed=0;
                for (; i>=0 && traversed++<64; i=marks[i].next) {
                    auto &m = marks[i];
                    if (m.tag != tag) continue;
                    if (++matches > 16000) break;
                    ++votes[Candidate{m.art, x-7-m.x, y-m.y, m.mirror}];
                }
                if (matches>16000) break;
            }
            if (matches>16000) break;
        }
        std::vector<Match> candidates;
        unsigned loads=0;
        for (const auto &entry : votes) {
            const auto &c = entry.first;
            auto &r = art[c.id];
            if (entry.second < (r.markers >= 4 ? 2u : 1u) || r.failed) continue;
            bool fresh = !r.tex;
            if (fresh && loads >= 36) continue;
            if (!r.load(root,source,frame)) continue;
            if (fresh) { loaded.push_back(c.id); ++loads; }
            auto m = score(c,v);
            if (m.hit >= 4 && m.hit*100 >= m.total*(r.w>=400 ? 33 : 61))
                candidates.push_back(m);
        }
        std::sort(candidates.begin(), candidates.end(), [](const Match &a,const Match &b) {
            auto l = U64(a.hit)*b.total, r = U64(b.hit)*a.total;
            if (l != r) return l > r;
            if (a.hit != b.hit) return a.hit > b.hit;
            return a.c < b.c;
        });
        std::vector<Candidate> good;
        claimed.assign(size_t(v.w)*v.h, 0);
        for (auto &m : candidates) {
            auto &r = art[m.c.id];
            if (r.area() <= 90000) {
                int free = 0;
                spans(m.c, v, [&](int pixel) { if (!claimed[pixel]) ++free; });
                if (free*4 < m.hit) continue;
                spans(m.c, v, [&](int pixel) { claimed[pixel] = 1; });
            }
            key_mask(r);
            good.push_back(m.c);
        }
        std::sort(good.begin(), good.end(), [&](const Candidate &a,const Candidate &b) {
            if (art[a.id].area() != art[b.id].area()) return art[a.id].area() > art[b.id].area();
            return a < b;
        });
        for (const auto &c : good) {
            paint(c,v);
            if (trace) std::cerr << "[hd] " << frame << ' ' << art[c.id].name << ' '
                                 << c.x << ',' << c.y << (c.orient ? " mirrored" : "") << '\n';
        }
        // Evict decoded frames once they have been absent for a few presentations.
        loaded.erase(std::remove_if(loaded.begin(), loaded.end(), [&](unsigned id) {
            auto &r = art[id];
            if (frame-r.tex->seen <= (r.w>=400 ? 3u : 12u)) return false;
            r.tex.reset(); return true;
        }),loaded.end());
        return unsigned(good.size());
    }
};

Scene scene;
fs::path folder;
std::map<U32, Clip> clips;
std::map<std::int64_t, std::string> movies;
unsigned presented, movie_frames, scene_frames, placements, rejected;
bool trace, use_art;

static void movie(U32 handle, std::int64_t offset, U32 frame, U32 count,
                  int width, int height, const Byte *indices) {
    if (!indices || width < 1 || width > 640 || height < 1 || height > 480 || frame >= count) return;
    try {
        auto [it, fresh] = clips.try_emplace(handle);
        auto &clip = it->second;
        if (fresh) {
            auto id = movies.find(offset);
            if (id == movies.end() || id->second.empty()) return;
            clip.key = id->second;
            clip.w = width;
            clip.h = height;
            auto film = std::make_unique<Avi>(folder / "movies" / (clip.key + ".avi"));
            if (film->count() != count) throw std::runtime_error("Frame count mismatch");
            clip.film = std::move(film);
            std::cerr << "[OpenNeverhood] Movie " << clip.key << " ready, " << count << " frames\n";
        }
        if (clip.film && clip.w == width && clip.h == height) clip.queue(frame, indices);
    } catch (const std::exception &e) {
        ++rejected;
        std::cerr << "[OpenNeverhood] Using the original movie. " << e.what() << '\n';
    }
}
static void closed(U32 handle) { clips.erase(handle); }
static int compose(const Byte *px, int pitch, int w, int h, U32 *out, const U32 *palette) {
    if (!px || !out || !palette || pitch < w || w < 1 || h < 1 || w > 1280 || h > 960) return 0;
    try {
        View v{px, pitch, w, h, out, palette};
        ++presented;
        v.original();
        for (auto &entry : clips) {
            auto &clip = entry.second;
            if (clip.draw(v)) {
                if (trace) std::cerr << "[hd] " << presented << " movie " << clip.key
                                     << ' ' << clip.decoded << '\n';
                ++movie_frames;
                return 1;
            }
        }
        if (use_art) {
            auto n = scene.draw(folder, v, presented, trace);
            if (n) { placements += n; ++scene_frames; }
        }
        return 1;
    } catch (const std::exception &e) {
        if (!rejected++) std::cerr << "[OpenNeverhood] Presenter fallback. " << e.what() << '\n';
        return 0;
    }
}
} // namespace

void init_presenter(NhPresenter &presenter, const std::filesystem::path &root,
                    const onh::Archive &game) {
    folder = root;
    trace = std::getenv("ONH_TRACE") != nullptr;
    for (const auto &entry : game.entries()) {
        if (entry.type != 10 || entry.mode == 101 || game.find(entry.id) != &entry) continue;
        char id[9];
        std::snprintf(id, sizeof id, "%08X", static_cast<unsigned>(entry.id));
        auto [it, fresh] = movies.emplace(entry.offset, id);
        if (!fresh) it->second.clear(); // ambiguous offset
    }
    try {
        scene.open(folder);
        use_art = true;
    } catch (const std::exception &e) {
        std::cerr << "[OpenNeverhood] Using retail artwork. " << e.what() << '\n';
    }
    presenter.compose = compose;
    presenter.movie = movie;
    presenter.closed = closed;
}

void report_presenter() {
    std::cerr << "[OpenNeverhood] presented=" << presented << " movies=" << movie_frames
              << " scenes=" << scene_frames << " placements=" << placements
              << " errors=" << rejected << '\n';
}
