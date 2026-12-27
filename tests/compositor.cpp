// Exercise the actual presenter without loading a guest executable or a bank.
#include "presenter.hpp"
#include "presentation.h"
#include "display.hpp"

using namespace onh::display;

static void movie_frames(const fs::path &root) {
    for (const char *name : {"wrong-tag.avi", "wrong-size.avi"}) {
        Avi changed(root / name);
        Picture p;
        changed.start_playback();
        if (!changed.frame(0,3,2,p) || changed.frame(1,3,2,p))
            throw std::runtime_error("Stale index overrode the packet header");
    }
    for (const char *name : {"ordered.avi", "stale.avi", "split.avi"}) {
        Avi film(root / name);
        film.start_playback();
        if (film.count() != 47 || (std::string(name) == "split.avi" && film.splits() != std::vector<unsigned>{31}))
            throw std::runtime_error("Lost indexed or continuation frames");
        Picture picture;
        auto check = [&](unsigned i) {
            if (!film.frame(i, 3, 2, picture) || picture.pixels.front() != rgb(i, 11, 49) ||
                picture.pixels.back() != rgb(i+2, 12, 49))
                throw std::runtime_error("Wrong movie packet at frame " + std::to_string(i));
        };
        // Seek while a forward read is pending, then restart from zero.
        for (unsigned i : {0, 1, 40, 2, 3, 0}) check(i);
        for (unsigned i = 0; i < 47; ++i) check(i);
        for (unsigned i : {0, 2, 2, 40, 30, 31, 1, 46}) check(i);
        if (film.frame(47, 3, 2, picture)) throw std::runtime_error("Accepted past-end frame");
    }
}

int main(int argc, char **argv) try {
    if (argc!=2) return 64;
    SDL_SetMainReady();
    movie_frames(argv[1]);
    NhPresenter presenter{};
    init_presenter(presenter, argv[1], onh::Archive{});
    constexpr int w=16,h=16,pitch=19;
    std::array<Byte,pitch*h> frame{};
    std::array<U32,4*w*h> result{};
    std::array<U32,256> palette{};
    for (int i=0; i<256; ++i) palette[i]=U32(20+i%180) | 50u<<8 | 100u<<16;
    auto show = [&](int left, bool mirror, bool cover=false, bool overlay=false) {
        for (int y=0; y<h; ++y) for (int x=0; x<w; ++x)
            frame[y*pitch+x] = Byte(1+(y*w+x)%61);
        for (int y=0; y<10; ++y) for (int x=0; x<3; ++x) {
            if (x==1 && y==7) continue; // zero index masked by the game
            int sx=left+(mirror ? 2-x : x);
            if (sx>=0 && sx<w) frame[(y+3)*pitch+sx]=Byte(70+y*3+x);
        }
        if (overlay) frame[15*pitch+6]=111;
        if (cover) frame[8*pitch+left+1]=200;
        if (!presenter.compose(frame.data(),pitch,w,h,result.data(),palette.data()))
            throw std::runtime_error("Presenter unavailable");
    };
    auto check = [&](int x,int y,U32 color,const char *why) {
        if (result[y*2*w+x]!=color) throw std::runtime_error(why);
    };
    show(4,false);
    check(0,0,rgb(32,70,44),"Missing horizontal backdrop");
    check(8,6,rgb(175,130,122),"Missing narrow sprite");
    // The room palette agrees, but its rendered PNG can incorporate an
    // opaque zero that the game masked at draw time. Keep that edge live.
    check(9,20,from_palette(palette[91]),"Baked colour at a hidden room key");
    check(13,25,rgb(180,149,122),"Wrong texture extent");
    check(5,28,rgb(32,70,44),"Ghost animation on an unchanged wall");
    const auto stable=result;
    result.fill(0);
    show(4,false);
    if (stable!=result) throw std::runtime_error("Repeated frame needs a fresh output");
    const auto &stats = *onh_presentation();
    if (stats.reused!=1 || stats.presented!=2 || stats.kind!=ONH_SCENE ||
        std::string(stats.resource)!="I-B") throw std::runtime_error("Unexpected presentation report");
    // The vertical span ends in the second band but starts in the first.
    // Changing only the start must remove the cached marker in the next band.
    frame[3*pitch+4]=204;
    if (!presenter.compose(frame.data(),pitch,w,h,result.data(),palette.data()))
        throw std::runtime_error("Lost the modified marker");
    check(8,8,from_palette(palette[73]),"Stale vertical marker across a band");
    show(4,false,false,true);
    check(13,31,rgb(195,35,45),"Real animation over room pixels lost");
    show(4,false);
    check(5,28,rgb(32,70,44),"Stale animation after last frame");
    show(4,true);
    check(8,6,rgb(180,130,122),"Mirrored left pixel");
    check(12,20,from_palette(palette[91]),"Mirrored room key");
    check(13,25,rgb(175,149,122),"Mirrored right pixel");
    show(14,false);
    check(31,6,rgb(178,130,122),"Right clipping");
    show(4,false,true);
    check(10,16,from_palette(palette[200]),"Foreground overlay");
    check(8,16,rgb(175,140,122),"Visible neighbour");
    // Change one used slot. Even unchanged slots must return to the live path.
    palette[99]+=12;
    palette[0]=0x00ff4b; // the colour key must stay invisible
    show(4,false);
    check(8,6,from_palette(palette[70]),"Stale room colours");
    check(13,25,from_palette(palette[99]),"Live palette ignored");
    check(9,20,from_palette(palette[91]),"Masked neighbour bled through the sprite");
    check(9,18,mix(from_palette(palette[88]),from_palette(palette[89]),128),
          "Lost visible neighbour");
    show(4,true);
    check(12,20,from_palette(palette[91]),"Mirrored masked neighbour");
    check(12,18,mix(from_palette(palette[88]),from_palette(palette[89]),128),
          "Lost mirrored neighbour");
    palette[99]-=12;
    palette[0]=20u | 50u<<8 | 100u<<16;
    show(4,false);
    check(8,6,rgb(175,130,122),"Colour restoration after palette cycle");
    frame[10*pitch+5]=0;
    if (!presenter.compose(frame.data(),pitch,w,h,result.data(),palette.data()))
        throw std::runtime_error("Lost visible colour zero");
    check(9,20,rgb(176,144,122),"Visible zero disabled a valid room pixel");
    // A fade retains model detail. A slot that changes hue belongs to
    // the live palette, even though its index still matches the wall.
    const auto original = palette[1];
    palette[1]=10u | 25u<<8 | 50u<<16;
    show(4,false);
    check(0,0,rgb(15,35,22),"Lost shading during a fade");
    palette[1]=47u | 86u<<8 | 70u<<16;
    show(4,false);
    check(0,0,from_palette(palette[1]),"Stale shading on a recoloured slot");
    check(2,0,rgb(32,70,44),"Recolour affected another slot");
    palette[1]=original;
    show(4,false);
    check(0,0,rgb(32,70,44),"Lost detail after a palette cycle");
    if (stats.errors || stats.movies || stats.scenes!=stats.presented)
        throw std::runtime_error("Unexpected presentation counters");
    // A large cutout behind the wall may show only its upper half. An
    // occluder inside that half stays in front. The same marker counts
    // against an unrelated lower half must not activate the replacement.
    auto door = [&](bool reverse, bool wall) {
        for (int y=0; y<h; ++y) for (int x=0; x<w; ++x)
            frame[y*pitch+x] = Byte(1+(y*w+x)%61);
        for (int y=0; y<12; ++y) for (int x=0; x<12; ++x) {
            auto &value = frame[(y+2)*pitch+x+2];
            if (y<6) value = Byte(100+y*12+(reverse ? 11-x : x));
            else if (!wall) value = 69;
        }
        frame[7*pitch+6] = 64;
        if (!presenter.compose(frame.data(),pitch,w,h,result.data(),palette.data()))
            throw std::runtime_error("Missing wall");
    };
    for (bool reverse : {false,true}) {
        door(reverse,true);
        auto blue = rgb(reverse ? 35 : 20,65,209);
        check(8,14,blue,"Missed half-hidden object");
        check(8,15,mix(blue,rgb(32,70,44),80),"Unfiltered inner edge");
        check(8,16,rgb(32,70,44),"Hidden part painted on the wall");
        check(12,15,from_palette(palette[64]),"Occluder overwritten");
        door(reverse,false);
        check(8,14,from_palette(palette[reverse ? 169 : 162]),"False match over another layer");
    }
    // One cursor tile is visible. Match every nonzero source pixel and
    // confine the new detail to the original mask, even at the top edge.
    auto pointer = [&](int tile, int top, bool covered, bool fade) {
        constexpr int width=48, height=40, stride=51, left=3;
        std::array<Byte,stride*height> src{};
        std::array<U32,4*width*height> pixels{};
        auto pal=palette;
        Byte background=tile==20 ? 0 : 34;
        src.fill(background);
        for (int y=std::max(10,-top); y<22; ++y)
            for (int x=8; x<24; ++x)
                src[(y+top)*stride+left+x]=Byte(101+2*tile+x-8+3*(y-10));
        if (covered) src[(top+18)*stride+left+20]=202;
        if (fade) pal[101+2*tile+6]=0x192331;
        if (!presenter.compose(src.data(),stride,width,height,pixels.data(),pal.data()))
            throw std::runtime_error("Pointer fixture unavailable");
        auto probe = [&](int x,int y,U32 expected) {
            if (pixels[y*2*width+x]!=expected) throw std::runtime_error("Pointer tile mismatch");
        };
        int y=(top+12)*2, first=101+2*tile+6;
        U32 bg=from_palette(pal[background]), ink=from_palette(pal[first]);
        probe((left+8)*2-1,y,bg);
        probe((left+8)*2,y,covered ? ink : mix(ink,bg,107));
        probe((left+8)*2+1,y,covered ? ink : mix(ink,from_palette(pal[first+1]),107));
        if (covered) probe((left+20)*2,(top+18)*2,from_palette(pal[202]));
    };
    pointer(17,3,false,false);
    pointer(17,3,false,false);
    pointer(17,3,false,true);
    pointer(13,3,true,false);
    pointer(4,-12,false,false);
    auto placements=stats.placements;
    pointer(20,3,false,false);
    if (placements!=stats.placements)
        throw std::runtime_error("Cursor sheet leaked into scene placements");
    // Match a real frame against a tiny AVI with a deliberately invalid
    // picture. No underlay should be disturbed by a failed decode.
    Clip broken;
    broken.film = std::make_unique<Avi>(fs::path(argv[1])/"incomplete.avi");
    broken.w=w; broken.h=h;
    std::array<Byte,w*h> ids{};
    for (int y=0; y<h; ++y) std::memcpy(ids.data()+y*w,frame.data()+y*pitch,w);
    broken.queue(0,ids.data());
    View view{frame.data(),pitch,w,h,result.data(),palette.data()};
    bool touched=false;
    if (broken.draw(view,[&](bool){ touched=true; }) || touched || broken.film || !broken.bad_packet)
        throw std::runtime_error("Bad movie frame changed the background");
    std::cout << "PASS placement, backdrop, mirror, clipping, occlusion, palette, pointer tiles, masks and fallback\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
