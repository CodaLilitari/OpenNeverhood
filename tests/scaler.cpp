// SDL readback including the final resampling step. The optional comparison
// mode runs on an existing local HD frame, with no desktop capture.
#include "display.hpp"
#include "scaler.h"
#include <chrono>

using namespace onh::display;

static void check(bool ok, const char *what) {
    if (!ok) throw std::runtime_error(std::string(what)+" "+SDL_GetError());
}

struct Target {
    SDL_Surface *surface;
    SDL_Renderer *renderer;
    OnhScale *state{};

    Target(int w, int h) : surface(SDL_CreateRGBSurfaceWithFormat(0,w,h,32,SDL_PIXELFORMAT_RGB888)),
                          renderer(surface ? SDL_CreateSoftwareRenderer(surface) : nullptr) {
        check(renderer, "software renderer");
        SDL_SetRenderDrawColor(renderer,1,2,3,255);
        SDL_RenderClear(renderer);
    }
    ~Target() {
        onh_scale_destroy(state);
        SDL_DestroyRenderer(renderer);
        SDL_FreeSurface(surface);
    }
    void read() {
        check(!SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGB888, surface->pixels,
                                    surface->pitch), "readback");
    }
    U32 rgb(int x, int y) const {
        return ((U32 *)surface->pixels)[y*(surface->pitch/4)+x]&0xffffffu;
    }
};

static void synthetic() {
    Target t(190,150);
    std::vector<U32> image(96*72,0x7f33b1);
    for (int dim : {96, 145, 166, 55, 32, 31}) {
        SDL_Rect dst{3,7,dim,dim*3/4};
        bool use = dim != 96 && dim >= 32;
        check(!!onh_scale_draw(&t.state,t.renderer,image.data(),96,72,&dst) == use,"scale branch");
        if (!use) continue;
        t.read();
        for (int y=0; y<dst.h; ++y)
            for (int x=0; x<dst.w; ++x) check(t.rgb(dst.x+x,dst.y+y)==0x7f33b1,"constant color");
        check(t.rgb(2,7)==0x010203 && t.rgb(3,6)==0x010203, "viewport");
    }
    for (int i=0; i<96*72; ++i) image[i] = (i%2) ? 0xffffff : 0;
    SDL_Rect dst{0,0,48,36};
    check(onh_scale_draw(&t.state,t.renderer,image.data(),96,72,&dst),"area filter");
    t.read();
    for (int x=0; x<48; ++x) check(t.rgb(x,15)==0x808080, "half-scale coverage");
    for (int i=0; i<96*72; ++i) image[i] = (i%96 < 48) ? 0x383838 : 0xc0c0c0;
    dst = {0,0,173,127};
    check(onh_scale_draw(&t.state,t.renderer,image.data(),96,72,&dst),"edge filter");
    t.read();
    for (int y=0; y<dst.h; ++y)
        for (int x=0; x<dst.w; ++x)
            check(t.rgb(x,y)>=0x383838 && t.rgb(x,y)<=0xc0c0c0, "ringing on step edge");
    std::cout << "PASS viewport, resize, bypass, constant color, area coverage and bounded edges\n";
}

static void compare(SDL_Surface *src, const fs::path &dir, int w, int h) {
    Target t(w,h);
    SDL_Rect dst = {0,0,w,h};
    check(src->pitch == 4*src->w, "source alignment");
    auto save = [&](std::string mode) {
        t.read();
        auto path = dir / (mode + "-" + std::to_string(w) + "x" + std::to_string(h) + ".png");
        check(!fs::exists(path) && IMG_SavePNG(t.surface,path.u8string().c_str())==0,"image write");
    };
    auto *original = SDL_CreateTextureFromSurface(t.renderer,src);
    check(original, "original texture");
    int k = std::min(w/src->w,h/src->h);
    if (k >= 1 && (k*src->w != w || k*src->h != h)) {
        auto *temp = SDL_CreateTexture(t.renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_TARGET,
                                       k*src->w,k*src->h);
        check(temp && !SDL_SetRenderTarget(t.renderer,temp),"intermediate target");
        SDL_SetTextureScaleMode(original, SDL_ScaleModeNearest);
        check(!SDL_RenderCopy(t.renderer,original,nullptr,nullptr), "integer prescale");
        SDL_SetRenderTarget(t.renderer,nullptr);
        SDL_SetTextureScaleMode(temp, SDL_ScaleModeLinear);
        check(!SDL_RenderCopy(t.renderer,temp,nullptr,&dst), "linear stretch");
        SDL_DestroyTexture(temp);
    } else {
        SDL_SetTextureScaleMode(original, SDL_ScaleModeNearest);
        check(!SDL_RenderCopy(t.renderer,original,nullptr,&dst),"nearest");
    }
    save("classic");
    SDL_SetTextureScaleMode(original,SDL_ScaleModeLinear);
    check(!SDL_RenderCopy(t.renderer,original,nullptr,&dst),"linear");
    save("linear");
    SDL_DestroyTexture(original);
    using Clock = std::chrono::steady_clock;
    std::array<double, 7> times{};
    for (double &trial : times) {
        auto start = Clock::now();
        check(onh_scale_draw(&t.state,t.renderer,(const U32 *)src->pixels,src->w,src->h,&dst),
              "HD filter");
        SDL_RenderFlush(t.renderer);
        trial = std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    }
    std::sort(times.begin(),times.end());
    std::cout << w << "x" << h << " median " << times[3] << " ms\n";
    save("filtered");
}

int main(int argc, char **argv) try {
    SDL_SetMainReady();
    synthetic();
    if (argc==1) return 0;
    if (argc!=3) return 64;
    auto dir = fs::weakly_canonical(argv[2]);
    for (auto path=dir; ; path=path.parent_path()) {
        if (fs::exists(path/".git")) throw std::runtime_error("Keep captures outside Git");
        if (path == path.root_path()) break;
    }
    auto *loaded = IMG_Load(argv[1]);
    check(loaded && loaded->w == 1280 && loaded->h == 960, "expected local 2x gameplay frame");
    auto *src = SDL_ConvertSurfaceFormat(loaded,SDL_PIXELFORMAT_RGB888,0);
    SDL_FreeSurface(loaded);
    check(src && fs::create_directories(dir), "use a new output folder");
    for (int h : {720,1080,1440,2160}) compare(src,dir,h*4/3,h);
    SDL_FreeSurface(src);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
