/* HD presentation is deliberately downstream of game logic. Original pixel
 * indices decide occlusion, the engine owns animation and movie time, and the
 * presenter writes only its own 2x buffer. */
#include "presenter.hpp"
#include "display.hpp"
#include "pointer.hpp"
#include "presentation.h"
#include <cstdlib>
#include <map>
#include <tuple>

namespace {
using namespace onh::display;
constexpr int PaletteTolerance = 4;
OnhPresentation stats{};
unsigned pointer_frames{};
static void source_name(const std::string &value) {
    std::snprintf(stats.resource,sizeof stats.resource,"%s",value.c_str());
}

struct Texture {
    std::vector<Byte> indices, coverage, mixed, edge;
    std::string room;
    std::array<bool,256> used{};
    bool keyed{}, announced{};
    std::array<Byte, 1024> palette{};
    Picture picture;
    unsigned seen{};
};

struct Art {
    std::string name;
    int w{}, h{};
    U64 offset{};
    unsigned markers{};
    bool fixed{}, failed{}, vertical{};
    std::unique_ptr<Texture> tex;
    std::unique_ptr<PointerSheet> pointers;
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
            for (int i=0; i<area(); ++i) if (a->coverage[i]) a->used[a->indices[i]] = true;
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
    // Record eligible pairs even when no variant has been generated yet.
    // A shared screen alone is insufficient during fades and colour cycling.
    bool matches_palette(const Texture &background, const View &v) const {
        for (unsigned i=0; i<256; ++i) {
            if (!tex->used[i]) continue;
            const auto *p = background.palette.data()+4*i;
            for (unsigned k=0; k<3; ++k) {
                int current = int((v.palette[i] >> (8*k))&255);
                if (std::abs(current-int(p[k]))>PaletteTolerance) return false;
            }
        }
        return true;
    }
    bool room_color(const fs::path &root, const Art &back, const View &v, bool trace) {
        if (fixed || !back.fixed || !back.tex) return false;
        auto &t = *tex;
        if (t.room != back.name) {
            t.room = back.name;
            t.picture = {};
            t.announced = false;
            auto path = root / "graphics" / "rooms" / t.room / (name + ".png");
            std::error_code error;
            if (fs::is_regular_file(path,error) &&
                !t.picture.decode(SDL_RWFromFile(path.string().c_str(), "rb"), 2*w, 2*h)) {
                ++stats.errors;
                std::cerr << "[OpenNeverhood] Unreadable room variant " << t.room << ' ' << name << '\n';
            }
        }
        if (t.picture.pixels.empty() || !matches_palette(*back.tex,v)) return false;
        if (trace && !t.announced) {
            std::cerr << "[hd-color] " << back.name << ' ' << name << '\n';
            t.announced = true;
        }
        return true;
    }
};

struct Candidate {
    unsigned id;
    int x,y,orient;
    int tile=-1;
    bool behind_wall{}, clipped{};
    bool operator<(const Candidate &other) const {
        return std::tie(id,x,y,orient,tile) < std::tie(other.id,other.x,other.y,other.orient,other.tile);
    }
};

struct Marker {
    U64 tag;
    unsigned art;
    int x,y,mirror,next,tile;
};

constexpr int Bits = 18;
constexpr int Buckets = 1 << Bits;
static int bucket(U64 key) { return int((key * 0x9e3779b97f4a7c15ULL) >> (64-Bits)); }

static U32 correct(U32 enhanced, const Byte *original, U32 current) {
    // A fade can dim or brighten the source. When channels move in
    // opposite directions beyond palette tolerance, the game has
    // repurposed this slot. The old RGB residual can add a colour fringe.
    const int dr = int(current & 255) - original[0];
    const int dg = int((current >> 8) & 255) - original[1];
    const int db = int((current >> 16) & 255) - original[2];
    if (std::min({dr,dg,db}) < -PaletteTolerance && std::max({dr,dg,db}) > PaletteTolerance)
        return from_palette(current);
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
    bool variants{};
    std::vector<int> buckets = std::vector<int>(Buckets, -1);
    std::array<int,4096> vertical_heads{};
    bool has_vertical{};
    std::vector<U64> columns;
    std::vector<Marker> marks;
    std::ifstream source;
    std::vector<unsigned> loaded;
    void marker(U64 key, unsigned id, int x, int y, int mirror, bool down, int tile=-1) {
        auto &head = down ? vertical_heads[bucket(key)&4095] : buckets[bucket(key)];
        marks.push_back({key,id,x,y,mirror,head,tile});
        head = int(marks.size()-1);
    }

    Candidate last_pointer{};
    void pointer_log(const Candidate &c, unsigned frame, bool trace) const {
        if (c.tile<0) return;
        ++pointer_frames;
        if (trace) std::fprintf(stderr,"[hd-pointer] %u %s %d %d,%d\n",
                                frame,art[c.id].name.c_str(),c.tile,c.x,c.y);
    }
    unsigned sheets{};
    void index_pointers() {
        if (!sheets || std::getenv("ONH_ORIGINAL_POINTER")) return;
        std::vector<unsigned char> depth(Buckets);
        for (unsigned id=0; id<art.size(); ++id) {
            auto &r=art[id];
            if (!r.pointers) continue;
            r.pointers->index([&](U64 key,int x,int y,int tile) {
                // Cursor tags are prepended to a regular bucket. Bound the
                // prefix independently of the original scene marker chain.
                auto &length=depth[bucket(key)];
                if (length<128) {
                    marker(key,id,x,y,0,false,tile);
                    ++length;
                }
            });
        }
        std::cerr << "[OpenNeverhood] " << sheets << " pointer sheets\n";
    }

    // Reuse the last completed scene only when both the indices and every
    // palette entry still agree. Scrolling, cursor movement, palette cycling
    // and fades all invalidate the output. Clips are always tried first.
    std::vector<Byte> last_view;
    std::vector<U32> last_output;
    std::array<U32,256> last_palette{};
    std::vector<Candidate> last_good;
    std::string last_room;
    int last_base = -1;
    int last_w{}, last_h{};
    bool same(const View &v) const {
        if (v.w!=last_w || v.h!=last_h ||
            std::memcmp(v.palette,last_palette.data(),sizeof last_palette)) return false;
        for (int y=0; y<v.h; ++y)
            if (std::memcmp(last_view.data()+y*v.w, v.px+y*v.pitch, v.w)) return false;
        return true;
    }
    void remember(const View &v, const std::vector<Candidate> &good) {
        last_view.resize(size_t(v.w)*v.h);
        for (int y=0; y<v.h; ++y)
            std::memcpy(last_view.data()+y*v.w, v.px+y*v.pitch, v.w);
        std::memcpy(last_palette.data(), v.palette, sizeof last_palette);
        last_output.assign(v.output,v.output+size_t(v.w)*v.h*4);
        last_good = good;
        last_w = v.w;
        last_h = v.h;
    }
    void log(unsigned frame, const Candidate &c, const View &v) const {
        const auto &item = art[c.id];
        const char *room = "";
        if (!item.fixed) {
            bool fits = last_base >= 0 && item.matches_palette(*art[last_base].tex,v);
            room = fits ? last_room.c_str() : "-";
        }
        std::fprintf(stderr, "[hd] %u %s %d,%d%s%s%s\n", frame, item.name.c_str(), c.x, c.y,
                     c.orient ? " mirrored" : "", item.fixed ? "" : " palette=", room);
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
                    action((y+c.y)*v.w+(x+c.x),a.indices[i]);
            }
    }

    // Some doors and windows slide *behind* a foreground part of the room.
    // A low total score alone is inconclusive. Require two markers, a large
    // visible patch and direct agreement everywhere else except the wall
    // and a small allowance for e.g. the cursor. Never paint that allowance.
    bool wall_cover(const Match &m, const Texture &back, const View &v) const {
        int visible = 0, conflicts = 0;
        const auto &c = m.c;
        const auto &item = art[c.id];
        const auto &a = *item.tex;
        for (int y=std::max(0,-c.y); y<std::min(item.h,v.h-c.y); ++y)
            for (int x=std::max(0,-c.x); x<std::min(item.w,v.w-c.x); ++x) {
                int i = y*item.w + (c.orient ? item.w-1-x : x);
                if (!a.coverage[i] || !a.indices[i]) continue;
                int p = (y+c.y)*v.w+x+c.x;
                Byte actual = v.at(x+c.x,y+c.y);
                if (back.coverage[p] && actual == back.indices[p]) continue;
                if (actual == a.indices[i]) ++visible;
                else ++conflicts;
            }
        return visible >= 64 && visible*4 >= m.total && conflicts*32 <= visible;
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
    // Blend a cutout into the underlying room only along a verified
    // boundary. A foreground object that hides it must keep its original pixels.
    int neighbour(const Candidate &c, const View &v, const Texture &back,
                  int ix, int iy, bool want_sprite) const {
        const Art &r = art[c.id];
        const Texture &a = *r.tex;
        for (auto [dx,dy] : std::array<std::pair<int,int>,8>{{
                {0,1},{0,-1},{1,0},{-1,0},{1,1},{1,-1},{-1,-1},{-1,1}}}) {
            int x=ix+dx, y=iy+dy;
            if (x<0 || x>=r.w || y<0 || y>=r.h) continue;
            int u=c.x+(c.orient?r.w-1-x:x), b=c.y+y;
            if (u<0 || b<0 || u>=v.w || b>=v.h) continue;
            int index=y*r.w+x;
            if (want_sprite) {
                if (a.coverage[index] && a.indices[index]==v.at(u,b) &&
                    (a.edge.empty() || !a.edge[index])) return index;
            } else if (!a.coverage[index] && back.indices[b*v.w+u]==v.at(u,b)) return index;
        }
        return -1;
    }

    // For an opaque sprite composited through a hole in the backdrop the
    // asset's own alpha cannot describe that hole. Check the live indices on
    // both sides. Only the inside half-pixel samples may blend into the wall.
    unsigned wall_sides(const Candidate &c, const View &v, const Texture &back,
                        int x, int y, int screen) const {
        const auto &item = art[c.id];
        const auto &a = *item.tex;
        auto hidden = [&](int dx, int dy) {
            int u = x+dx, b = y+dy;
            if (u<0 || u>=item.w || b<0 || b>=item.h ||
                c.x+u<0 || c.x+u>=v.w || c.y+b<0 || c.y+b>=v.h) return false;
            int i = b*item.w+(c.orient ? item.w-1-u : u);
            int p = screen+dx+dy*v.w;
            return a.coverage[i] && a.indices[i] && (a.edge.empty() || !a.edge[i]) &&
                   !claimed[p] && back.coverage[p] && a.indices[i]!=back.indices[p] &&
                   v.at(c.x+u,c.y+b)==back.indices[p];
        };
        return hidden(-1,0) | hidden(1,0)<<1 | hidden(0,-1)<<2 | hidden(0,1)<<3;
    }

    // A room PNG can bake in a zero-colour neighbour even when the guest
    // later hides it. Fall back locally to the indexed texture at that edge.
    static bool hidden_key(const Art &r, const View &v, const Candidate &c, int x, int y) {
        const auto &a=*r.tex;
        for (int row=std::max(0,y-1); row<=std::min(r.h-1,y+1); ++row)
            for (int col=std::max(0,x-1); col<=std::min(r.w-1,x+1); ++col) {
                const int i=row*r.w+(c.orient ? r.w-1-col : col);
                if (!a.coverage[i] || a.indices[i]) continue;
                int u=c.x+col, b=c.y+row;
                if (u>=0 && u<v.w && b>=0 && b<v.h && v.at(u,b)!=0) return true;
            }
        return false;
    }

    void paint(const Candidate &c, const View &v, const Texture *back, bool room) const {
        const auto &r = art[c.id];
        const auto &a = *r.tex;
        const bool rgba = r.fixed || room;
        const bool cutout = back && rgba && back!=&a;
        const auto &palette = room ? back->palette : a.palette;
        std::array<bool,256> exact{};
        if (rgba) for (unsigned i=0; i<256; ++i) {
            auto p = palette.data()+4*i;
            exact[i] = (v.palette[i]&0xffffffu) == (U32(p[0]) | U32(p[1])<<8 | U32(p[2])<<16);
        }
        int left = std::max(0,-c.x), right = std::min(r.w,v.w-c.x);
        for (int y=std::max(0,-c.y); y<std::min(r.h,v.h-c.y); ++y) {
            for (int x=left; x<right; ++x) {
                int ix = c.orient ? r.w-1-x : x;
                int index = y*r.w+ix;
                int bx = c.x+x, by = c.y+y, screen = by*v.w+bx;
                Byte id = a.indices[index];
                bool outside = a.coverage[index]==0;
                if (!a.edge.empty() && a.edge[index]) continue;
                if (c.behind_wall && (outside || !id || !back || back->indices[screen]==id)) continue;
                if (outside) {
                    if (!cutout || claimed[screen] || back->indices[screen]!=v.at(bx,by)) continue;
                    auto first = (y*2)*2*r.w+2*ix;
                    auto next = first+2*r.w;
                    auto &p = a.picture.pixels;
                    if (!((p[first]|p[first+1]|p[next]|p[next+1])>>24)) continue;
                    int inner = neighbour(c,v,*back,ix,y,true);
                    if (inner<0) continue;
                    id = a.indices[inner];
                } else if (id != v.at(bx,by)) continue;
                unsigned sides = 0;
                if (c.clipped && cutout && !outside && id && id!=back->indices[screen])
                    sides = wall_sides(c,v,*back,x,y,screen);
                const bool live = room && a.used[0] && !outside && id && hidden_key(r,v,c,x,y);
                int room_edge = -1;
                for (int k=0; k<2; ++k) {
                    U32 *dst = v.row(by*2+k)+2*bx;
                    for (int j=0; j<2; ++j) {
                        int at = (y*2+k)*2*r.w+2*ix+(c.orient ? 1-j : j);
                        U32 color;
                        unsigned alpha;
                        if (rgba && !live) {
                            auto s = a.picture.pixels[at];
                            alpha = s>>24;
                            if (!alpha) continue;
                            color = exact[id] ? s|0xff000000u : correct(s, palette.data()+4*id, v.palette[id]);
                        } else {
                            const Byte *data = a.mixed.data()+4*at;
                            alpha = data[3];
                            color = from_palette(v.palette[id]);
                            if (data[2] && data[1]!=id) {
                                // The index texture may sample a colour key
                                // or a pixel now hidden by a closer layer.
                                // Mix only colours still visible on this
                                // side of the source pixel. j is screen
                                // space, so this also handles mirroring.
                                const int u = bx+(j ? 1 : -1), b = by+(k ? 1 : -1);
                                const bool col = u>=0 && u<v.w, row = b>=0 && b<v.h;
                                const Byte other = data[1];
                                if ((col && v.at(u,by)==other) ||
                                    (row && v.at(bx,b)==other) ||
                                    (col && row && v.at(u,b)==other))
                                    color = mix(color,from_palette(v.palette[other]),data[2]);
                            }
                        }
                        if (alpha==255) {
                            if (sides & (1u<<j)) color = mix(color,dst[j ? 2 : -1],80);
                            if (sides & (4u<<k)) color = mix(color,dst[j+(k ? 2 : -2)*v.w],80);
                            dst[j]=color;
                            continue;
                        }
                        U32 below = dst[j];
                        if (cutout && !outside) {
                            if (room_edge<0) room_edge = neighbour(c,v,*back,ix,y,false)>=0;
                            if (room_edge) {
                                auto s = back->picture.pixels[(2*by+k)*2*v.w+2*bx+j];
                                Byte background=back->indices[screen];
                                below = correct(s,back->palette.data()+4*background,v.palette[background]);
                            }
                        }
                        dst[j] = mix(below, color, alpha);
                    }
                }
            }
        }
    }

    // Correct the backdrop once per palette. Only put it under pixels
    // still belonging to the room. This preserves overlays that have no
    // replacement, including unrecognized sprites and the live cursor.
    std::array<U32,256> wall_palette{};
    std::vector<U32> wall;
    int wall_id = -1;
    void backdrop(const Candidate &c, const View &v, const Texture &t) {
        if (wall_id != int(c.id) || std::memcmp(v.palette,wall_palette.data(),sizeof wall_palette)) {
            wall_id = -1;
            wall.resize(size_t(v.w)*v.h*4);
            View plain{t.indices.data(), v.w, v.w, v.h, wall.data(), v.palette};
            plain.original();
            paint(c,plain,&t,false);
            std::memcpy(wall_palette.data(),v.palette,sizeof wall_palette);
            wall_id = int(c.id);
        }
        std::memcpy(v.output,wall.data(),wall.size()*sizeof(U32));
        for (int y=0; y<v.h; ++y) {
            const auto *src = v.px+y*v.pitch;
            const auto *back = t.indices.data()+y*v.w;
            if (!std::memcmp(src,back,v.w)) continue;
            for (int x=0; x<v.w; ++x) {
                if (src[x] == back[x]) continue;
                auto color = from_palette(v.palette[src[x]]);
                auto top = v.row(2*y)+2*x, bottom = top+2*v.w;
                top[0] = top[1] = bottom[0] = bottom[1] = color;
            }
        }
    }

    // Vertical tags end on the current line and start seven lines earlier.
    // A band can reuse its votes only if that entire footprint is unchanged.
    struct Band { std::vector<Candidate> votes; unsigned horizontal{}, vertical{}; };
    std::vector<Band> bands;
    void scan(const View &v, std::map<Candidate, unsigned> &votes, bool previous) {
        unsigned across=16000, down=2400;
        bands.resize((v.h+7)/8);
        if (has_vertical) columns.assign(v.w,0);
        bool skipped = false;
        for (int top=0; top<v.h && across; top+=8) {
            int low = std::max(0,top-7), end = std::min(top+8,v.h);
            auto &band = bands[top/8];
            bool unchanged = previous && band.horizontal < across && band.vertical < down;
            for (int y=low; unchanged && y<end; ++y)
                unchanged = !std::memcmp(last_view.data()+y*v.w,v.px+y*v.pitch,v.w);
            if (unchanged) {
                across -= band.horizontal;
                down -= band.vertical;
                skipped = true;
            } else {
                if (has_vertical && skipped && down) {
                    columns.assign(v.w,0);
                    for (int y=low; y<top; ++y)
                        for (int x=0; x<v.w; ++x) columns[x] = (columns[x]<<8)|v.at(x,y);
                }
                skipped = false;
                band.votes.clear();
                band.horizontal = across;
                band.vertical = down;
                // Repeated pointer patterns must never use up room or
                // sprite votes. A per-band cap also survives cached scans.
                unsigned cursor_votes=0;
                auto observe = [&](int i, U64 tag, int x, int y, unsigned &budget) {
                    for (int n=0; i>=0 && n<128 && budget; i=marks[i].next) {
                        const auto &m=marks[i];
                        if (m.tile>=0) {
                            if (m.tag!=tag || cursor_votes>=256) continue;
                            ++cursor_votes;
                        } else {
                            ++n;
                            if (m.tag!=tag) continue;
                            --budget;
                        }
                        band.votes.push_back({m.art,x-m.x,y-m.y,m.mirror,m.tile});
                    }
                };
                for (int y=top; y<end && across; ++y) {
                    U64 tag = 0;
                    for (int x=0; x<v.w; ++x) {
                        auto id = v.at(x,y);
                        tag = (tag<<8) | id;
                        if (x>=7 && tag) observe(buckets[bucket(tag)],tag,x,y,across);
                        if (has_vertical && down) {
                            auto &col=columns[x];
                            col=(col<<8) | id;
                            if (y>=7 && col) observe(vertical_heads[bucket(col)&4095],col,x,y,down);
                        }
                    }
                }
                band.horizontal -= across;
                band.vertical -= down;
            }
            for (auto &c : band.votes) ++votes[c];
        }
        // A truncated band and those below it cannot seed a later scan.
        if (!across || !down) bands.clear();
    }

    void read_markers(std::istream &in, bool down) {
        if (read_text(in,4) != (down ? "ONHV" : "ONHP") || read_le(in,4) != 1)
            throw std::runtime_error("Unexpected placement data format");
        while (in.peek() != EOF) {
            if (art.size() >= 65535) throw std::runtime_error("Too many textures");
            unsigned id = unsigned(art.size());
            Art item;
            item.vertical = down;
            item.w = int(read_le(in,2)); item.h = int(read_le(in,2));
            U64 lo = read_le(in,4), hi = read_le(in,4);
            item.offset = lo | hi<<32;
            item.fixed = read_le(in,2) == 1024;
            unsigned len = read_le(in,1);
            item.markers = read_le(in,1);
            item.name = read_text(in, len);
            if (item.w < (down?1:8) || item.w > 2048 || item.h < (down?8:1) || item.h > 1024 ||
                item.markers > 32 || !len || len > 64 ||
                item.name.find_first_not_of("0123456789ABCDEFHISTM-") != std::string::npos)
                throw std::runtime_error("Invalid raster placement");
            // A tile over index zero can look exactly like a clipped full
            // sheet. Classify the sheet before inserting any scene markers,
            // including when the player prefers the original cursor.
            if (!item.fixed && !down && item.w==PointerSheet::Width &&
                item.h==PointerSheet::Height && sheets<512) {
                auto sheet=std::make_unique<PointerSheet>();
                if (sheet->read(source,item.offset)) {
                    item.pointers=std::move(sheet);
                    ++sheets;
                }
            }
            for (unsigned i=0; i<item.markers; ++i) {
                int x = int(read_le(in,2)), y = int(read_le(in,2));
                if (x+(down?1:8)>item.w || y+(down?8:1)>item.h) throw std::runtime_error("Invalid marker");
                auto tag = read_text(in,8);
                if (item.pointers) continue;
                U64 normal=0, backwards=0;
                for (int j=0; j<8; ++j) {
                    normal = normal<<8 | Byte(tag[j]);
                    backwards = backwards<<8 | Byte(tag[7-j]);
                }
                // Store coordinates of the final byte in the eight-pixel span.
                if (down) {
                    marker(normal,id,x,y+7,0,true);
                    if (item.w>1) marker(normal,id,item.w-1-x,y+7,1,true);
                } else {
                    marker(normal,id,x+7,y,0,false);
                    if (normal!=backwards) marker(backwards,id,item.w-1-x,y,1,false);
                }
            }
            art.push_back(std::move(item));
        }
    }

public:
    void open(const fs::path &root) {
        auto dir = root/"graphics";
        variants = fs::is_directory(dir/"rooms");
        std::ifstream in(dir/"placements.bin", std::ios::binary);
        source.open(dir/"raster.bin", std::ios::binary);
        if (!in || !source) {
            std::cerr << "[OpenNeverhood] No graphics index, using retail artwork\n";
            return;
        }
        read_markers(in,false);
        std::ifstream more(dir/"vertical.bin", std::ios::binary);
        if (more) {
            vertical_heads.fill(-1);
            read_markers(more,true);
            has_vertical = true;
        }
        index_pointers();
        std::cerr << "[OpenNeverhood] " << art.size() << " indexed textures\n";
    }

    unsigned draw(const fs::path &root, const View &v, unsigned frame, bool trace) {
        if (art.empty()) { v.original(); return 0; }
        if (same(v)) {
            ++stats.reused;
            source_name(last_room);
            std::memcpy(v.output,last_output.data(),last_output.size()*sizeof(U32));
            for (const auto &c : last_good) {
                art[c.id].tex->seen = frame;
                if (trace) log(frame,c,v);
            }
            pointer_log(last_pointer,frame,trace);
            return unsigned(last_good.size());
        }
        bool reuse = last_w==v.w && last_h==v.h && !bands.empty();
        last_w = 0;
        std::map<Candidate, unsigned> votes;
        scan(v,votes,reuse);
        std::vector<Match> candidates;
        Candidate pointer{};
        int visible=63;
        unsigned loads=0;
        bool deferred=false;
        for (const auto &entry : votes) {
            const auto &c = entry.first;
            auto &r = art[c.id];
            if (c.tile>=0) {
                if (entry.second<2 || r.failed) continue;
                int n=r.pointers->match(c.tile,c.x,c.y,v);
                if (n>visible) { visible=n; pointer=c; }
                continue;
            }
            if (entry.second < (r.markers >= 4 ? 2u : 1u) || r.failed) continue;
            bool fresh = !r.tex;
            if (fresh && loads >= 36) { deferred=true; continue; }
            if (!r.load(root,source,frame)) {
                ++stats.errors;
                std::cerr << "[OpenNeverhood] Unreadable indexed texture " << r.name << '\n';
                continue;
            }
            if (fresh) { loaded.push_back(c.id); ++loads; }
            auto m = score(c,v);
            int threshold = r.vertical ? 85 : (r.w>=400 ? 33 : 61);
            bool strong = m.hit >= (r.vertical ? 8 : 4) && m.hit*100 >= m.total*threshold;
            if (!strong && (!r.fixed || r.vertical || r.area()>90000 || r.w>=400 ||
                            entry.second<2 || m.hit<64 || m.hit*4 < m.total)) continue;
            m.c.behind_wall = !strong;
            m.c.clipped = r.fixed && r.area()<=90000 && m.total-m.hit>=16;
            candidates.push_back(m);
        }
        std::sort(candidates.begin(), candidates.end(), [](const Match &a,const Match &b) {
            auto l = U64(a.hit)*b.total, r = U64(b.hit)*a.total;
            if (l != r) return l > r;
            if (a.hit != b.hit) return a.hit > b.hit;
            return a.c < b.c;
        });
        // Some animation frames include a large piece of the room around a
        // small moving part. An idle wall can match many such poses. Pick the
        // most strongly supported full background first, then require actual
        // foreground pixels before a smaller candidate can claim that space.
        const Match *base = nullptr;
        for (auto &m : candidates) {
            auto &r = art[m.c.id];
            if (!m.c.behind_wall && r.fixed && !m.c.orient && !m.c.x && !m.c.y && r.w==v.w && r.h==v.h &&
                (!base || m.hit > base->hit)) base = &m;
        }
        auto *background = base ? art[base->c.id].tex.get() : nullptr;
        std::vector<Candidate> good;
        claimed.assign(size_t(v.w)*v.h, 0);
        for (auto &m : candidates) {
            auto &r = art[m.c.id];
            if (m.c.behind_wall && (!background || !wall_cover(m,*background,v))) continue;
            if (&m != base && r.area() <= 90000) {
                int free = 0, distinct = 0;
                spans(m.c, v, [&](int pixel,Byte value) {
                    if (claimed[pixel] || (m.c.behind_wall && background->indices[pixel]==value)) return;
                    ++free;
                    if (background && (!background->coverage[pixel] ||
                        background->indices[pixel]!=value)) ++distinct;
                });
                // A single distinctive pixel can be enough for a tiny icon.
                if (free*4 < m.hit || (background && (!distinct || distinct*32 < free))) continue;
                spans(m.c, v, [&](int pixel,Byte value) {
                    if (!m.c.behind_wall || background->indices[pixel]!=value) claimed[pixel] = 1;
                });
            }
            key_mask(r);
            good.push_back(m.c);
        }
        std::sort(good.begin(), good.end(), [&](const Candidate &a,const Candidate &b) {
            if (art[a.id].area() != art[b.id].area()) return art[a.id].area() > art[b.id].area();
            return a < b;
        });
        const Art *back = base ? &art[base->c.id] : nullptr;
        last_room = back ? back->name : "";
        last_base = base ? int(base->c.id) : -1;
        source_name(last_room);
        bool first_is_base = base && !(good.front()<base->c) && !(base->c<good.front());
        if (first_is_base) backdrop(good.front(),v,*background);
        else v.original();
        for (const auto &c : good) {
            auto &item = art[c.id];
            bool room = variants && back && item.room_color(root,*back,v,trace);
            if (!first_is_base || &c!=&good.front()) paint(c,v,background,room);
            if (trace) log(frame,c,v);
        }
        // The game displays one cursor. Keep it out of the count of room
        // replacements, even in frames where it is the only recognized art.
        last_pointer=Candidate{};
        if (pointer.tile>=0) {
            auto &r=art[pointer.id];
            bool fresh=!r.tex;
            if (r.load(root,source,frame)) {
                if (fresh) loaded.push_back(pointer.id);
                r.pointers->draw(pointer.tile,pointer.x,pointer.y,v,r.tex->mixed.data());
                last_pointer=pointer;
                pointer_log(pointer,frame,trace);
            } else ++stats.errors;
        }
        // Evict decoded frames once they have been absent for a few presentations.
        loaded.erase(std::remove_if(loaded.begin(), loaded.end(), [&](unsigned id) {
            auto &r = art[id];
            if (frame-r.tex->seen <= (r.w>=400 ? 3u : 12u)) return false;
            r.tex.reset(); return true;
        }),loaded.end());
        if (!deferred) remember(v,good);
        return unsigned(good.size());
    }
};

Scene scene;
fs::path folder;
std::map<U32, Clip> clips;
std::map<std::int64_t, std::string> movies;
bool trace, use_art, use_movies;

static void movie(U32 handle, std::int64_t, U32 frame, U32 count,
                  int width, int height, const Byte *indices) {
    auto it = clips.find(handle);
    if (!indices || frame >= count || it == clips.end()) return;
    auto &clip = it->second;
    if (!clip.film || clip.w != width || clip.h != height) return;
    try {
        clip.queue(frame, indices);
    } catch (const std::exception &e) {
        clip.film.reset();
        ++stats.errors;
        std::cerr << "[OpenNeverhood] Using the original movie. " << e.what() << '\n';
    }
}
static void closed(U32 handle) { clips.erase(handle); }
static int compose(const Byte *px, int pitch, int w, int h, U32 *out, const U32 *palette) {
    if (!px || !out || !palette || pitch < w || w < 1 || h < 1 || w > 1280 || h > 960) return 0;
    try {
        View v{px, pitch, w, h, out, palette};
        ++stats.presented;
        stats.kind = ONH_SOURCE;
        stats.resource[0] = 0;
        stats.movie_frame = 0;
        auto underlay = [&](bool inset) {
            if (use_art && inset) {
                auto n = scene.draw(folder,v,stats.presented,trace);
                stats.placements += n;
                if (n) ++stats.composites;
            } else v.original();
        };
        for (auto &entry : clips) {
            auto &clip = entry.second;
            if (clip.draw(v,underlay)) {
                if (trace) std::cerr << "[hd] " << stats.presented << " movie " << clip.key
                                     << ' ' << clip.decoded << '\n';
                ++stats.movies;
                stats.kind = ONH_MOVIE;
                stats.movie_frame = unsigned(clip.decoded);
                source_name(clip.key);
                return 1;
            }
            if (clip.bad_packet) {
                clip.bad_packet = false;
                ++stats.errors;
                std::cerr << "[OpenNeverhood] Unreadable movie packet in " << clip.key
                          << ", returning to the original for this clip\n";
            }
        }
        if (use_art) {
            auto n = scene.draw(folder, v, stats.presented, trace);
            if (n) { stats.placements += n; ++stats.scenes; stats.kind = ONH_SCENE; }
        } else v.original();
        return 1;
    } catch (const std::exception &e) {
        if (!stats.errors++) std::cerr << "[OpenNeverhood] Presenter fallback. " << e.what() << '\n';
        return 0;
    }
}
} // namespace

/* Opening a large replacement can require disk seeks. Do it before the
 * first SmackDoFrame starts the movie clock and feeds the sound device. */
extern "C" void onh_prepare_movie(uint32_t handle, int64_t offset, uint32_t count,
                                  int width, int height) {
    if (!use_movies || width < 1 || width > 640 || height < 1 || height > 480) return;
    try {
        auto id = movies.find(offset);
        if (id == movies.end() || id->second.empty()) return;
        auto &clip = clips[handle];
        clip.key = id->second;
        clip.w = width;
        clip.h = height;
        auto film = std::make_unique<Avi>(folder / "movies" / (clip.key + ".avi"));
        if (film->count() != count) throw std::runtime_error("Frame count mismatch");
        film->start_playback();
        clip.film = std::move(film);
        std::cerr << "[OpenNeverhood] Movie " << clip.key << " ready, " << count << " frames\n";
    } catch (const std::exception &e) {
        ++stats.errors;
        std::cerr << "[OpenNeverhood] Using the original movie. " << e.what() << '\n';
    }
}

std::uint32_t movie_key(std::int64_t offset) {
    const auto it = movies.find(offset);
    if (it == movies.end() || it->second.empty()) return 0;
    return static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 16));
}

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
    use_movies = !std::getenv("ONH_ORIGINAL_MOVIES") && std::filesystem::is_directory(folder / "movies");
    const bool request_art = !std::getenv("ONH_ORIGINAL_GRAPHICS") &&
                             std::filesystem::is_directory(folder / "graphics");
    use_art = request_art;
    try {
        if (use_art) scene.open(folder);
    } catch (const std::exception &e) {
        ++stats.errors;
        use_art = false;
        std::cerr << "[OpenNeverhood] Using retail artwork. " << e.what() << '\n';
    }
    // Sound-only installations still use the offset catalog above, while
    // keeping the original video path and its native output resolution.
    // Keep recording source presentations after a damaged index, too.
    presenter.compose = (request_art || use_movies) ? compose : nullptr;
    presenter.movie = use_movies ? movie : nullptr;
    presenter.closed = use_movies ? closed : nullptr;
}

extern "C" const OnhPresentation *onh_presentation() { return &stats; }

void report_presenter() {
    if (pointer_frames) std::cerr << "[OpenNeverhood] pointer frames=" << pointer_frames << '\n';
    std::cerr << "[OpenNeverhood] presented=" << stats.presented << " movies=" << stats.movies
              << " scenes=" << stats.scenes << " placements=" << stats.placements
              << " errors=" << stats.errors << " reused=" << stats.reused
              << " composites=" << stats.composites << '\n';
}
