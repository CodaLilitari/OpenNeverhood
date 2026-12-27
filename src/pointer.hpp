#pragma once
#include "display.hpp"

namespace onh::display {

// The guest blits one tile of a sheet, using palette index zero as a key.
// Its final indexed frame is the authority for both position and visibility.
struct PointerSheet {
    static constexpr int Side = 32, Width = 3*Side, Height = 7*Side;
    std::array<Byte, Width*Height> pixels;

    static int origin(int tile) { return (tile/3 * Width + tile%3) * Side; }

    bool read(std::istream &source, U64 offset) {
        source.clear();
        source.seekg(std::streamoff(offset));
        if (!source.read(reinterpret_cast<char *>(pixels.data()), pixels.size())) return false;
        // Some opaque images have the same dimensions. Each pointer must
        // have a substantial silhouette and mostly transparent surround.
        for (int t=0; t<21; ++t) {
            int ink = 0;
            for (int y=0; y<Side; ++y)
                for (int x=0; x<Side; ++x)
                    ink += pixels[origin(t)+y*Width+x] != 0;
            if (ink<128 || ink>384) return false;
        }
        return true;
    }

    // Pick four different rows. Prefer changes of index, with a bias in
    // each direction so that a clipped pointer can still be recognized.
    template<class Add> void index(Add add) const {
        for (int t=0; t<21; ++t) {
            std::array<bool,Side> selected{};
            for (int pass=0; pass<4; ++pass) {
                int best=-100, row=-1, end=0;
                U64 tag=0;
                for (int y=0; y<Side; ++y) {
                    if (selected[y]) continue;
                    auto line = pixels.data()+origin(t)+y*Width;
                    for (int x=0; x<=Side-8; ++x) {
                        U64 bits = 0;
                        int transitions = 0;
                        for (int i=0; i<8; ++i) {
                            if (!line[x+i]) { bits=0; break; }
                            bits = (bits<<8) | line[x+i];
                            if (i && line[x+i]!=line[x+i-1]) ++transitions;
                        }
                        if (!bits || transitions<2) continue;
                        int bias = pass<2 ? y : x;
                        int score = transitions*5 + (pass%2 ? bias : -bias);
                        if (score>best) {
                            best=score; row=y; end=x+7; tag=bits;
                        }
                    }
                }
                if (row<0) break;
                add(tag,end,row,t);
                selected[row]=true;
            }
        }
    }

    int match(int tile, int left, int top, const View &v) const {
        int visible=0;
        for (int y=std::max(0,-top); y<std::min(Side,v.h-top); ++y) {
            auto line=pixels.data()+origin(tile)+y*Width;
            for (int x=std::max(0,-left); x<std::min(Side,v.w-left); ++x) {
                if (!line[x]) continue;
                if (line[x]!=v.at(left+x,top+y)) return 0;
                ++visible;
            }
        }
        return visible;
    }

    // Filter only the verified ink, including where the pointer crosses a
    // moving object. Never paint the key colour or write outside the mask.
    void draw(int tile, int left, int top, const View &v, const Byte *mixed) const {
        for (int y=std::max(0,-top); y<std::min(Side,v.h-top); ++y)
            for (int x=std::max(0,-left); x<std::min(Side,v.w-left); ++x) {
                int i=origin(tile)+y*Width+x;
                Byte id=pixels[i];
                if (!id) continue;
                for (int k=0; k<2; ++k) for (int j=0; j<2; ++j) {
                    int at=(2*(i/Width)+k)*2*Width + 2*(i%Width)+j;
                    auto m=mixed+4*at;
                    if (m[0]!=id || !m[2] || m[1]==id) continue;
                    int u=(left+x)*2+j, b=(top+y)*2+k;
                    U32 color=from_palette(v.palette[id]);
                    auto try_side = [&](int dx,int dy) {
                        if (x+dx<0 || x+dx>=Side || y+dy<0 || y+dy>=Side ||
                            u+dx<0 || u+dx>=2*v.w || b+dy<0 || b+dy>=2*v.h ||
                            pixels[i+dy*Width+dx]!=m[1]) return false;
                        U32 other=m[1] ? from_palette(v.palette[m[1]]) : v.row(b+dy)[u+dx];
                        v.row(b)[u]=mix(color,other,std::min(128,int(m[2])));
                        return true;
                    };
                    int dx=j?1:-1, dy=k?1:-1;
                    if (!try_side(dx,0) && !try_side(0,dy)) try_side(dx,dy);
                }
            }
    }
};

} // namespace onh::display
