// Exercise the actual presenter without loading a guest executable or a bank.
#include "presenter.hpp"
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
    auto show = [&](int left, bool mirror, bool cover=false) {
        for (int y=0; y<h; ++y) for (int x=0; x<w; ++x)
            frame[y*pitch+x] = Byte(1+(y*w+x)%61);
        for (int y=0; y<10; ++y) for (int x=0; x<3; ++x) {
            int sx=left+(mirror ? 2-x : x);
            if (sx>=0 && sx<w) frame[(y+3)*pitch+sx]=Byte(70+y*3+x);
        }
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
    show(4,false);
    check(8,6,from_palette(palette[70]),"Stale room colours");
    check(13,25,from_palette(palette[99]),"Live palette ignored");
    palette[99]-=12;
    show(4,false);
    check(8,6,rgb(175,130,122),"Colour restoration after palette cycle");
    std::cout << "PASS placement, mirror, clipping, occlusion, live palette and room colours\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
