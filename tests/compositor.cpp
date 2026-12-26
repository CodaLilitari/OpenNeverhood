// Exercise the actual presenter without loading a guest executable or a bank.
#include "presenter.hpp"
#include "presentation.h"
#include "display.hpp"

using namespace onh::display;

int main(int argc, char **argv) try {
    if (argc!=2) return 64;
    SDL_SetMainReady();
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
    if (stats.errors || stats.movies || stats.scenes!=stats.presented)
        throw std::runtime_error("Unexpected presentation counters");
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
    std::cout << "PASS placement, backdrop, mirror, clipping, occlusion, palette, masks and fallback\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
