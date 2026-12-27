// Read the owner's local pack using exactly the game's image decoders.
// The optional exhaustive mode is a codec test. It does not run any puzzles.
#include "onh/archive.hpp"
#include "display.hpp"
#include <map>
#include <set>

using namespace onh::display;

static void require(bool ok, const std::string &message) {
    if (!ok) throw std::runtime_error(message);
}

static std::string key(U32 id) {
    char name[9];
    std::snprintf(name, sizeof name, "%08X", (unsigned)id);
    return name;
}

static void layout(Clip &clip, int x0, int y0, int scale) {
    // Synthetic labels exercise cropping, inset video and overlay preservation
    // without relying on a particular location in a recorded scene.
    constexpr int W=640,H=480,pitch=656;
    std::vector<Byte> indices(clip.w*clip.h), buffer(pitch*H,0);
    std::array<U32,256> palette{};
    std::vector<U32> output(4*W*H,0);
    U32 seed=37;
    for (auto &index: indices) {
        seed=seed*1664525u+1013904223u;
        index=Byte((seed>>16)%250 + 1);
    }
    for (int y=0; y<clip.h*scale; ++y) for (int x=0; x<clip.w*scale; ++x) {
        if (x+x0<0 || x+x0>=W || y+y0<0 || y+y0>=H) continue;
        buffer[(y+y0)*pitch+x+x0]=indices[(y/scale)*clip.w+x/scale];
    }
    buffer[240*pitch+320]=255;
    clip.queue(0, indices.data());
    View view{buffer.data(),pitch,W,H,output.data(),palette.data()};
    const bool inset = x0>0 || y0>0 || x0+clip.w*scale<W || y0+clip.h*scale<H;
    unsigned prepared = 0;
    auto underlay = [&](bool needs_scene) {
        require(needs_scene==inset, "Wrong movie underlay "+clip.key);
        ++prepared;
        std::fill(output.begin(),output.end(),needs_scene ? 0x123456u : 0u);
    };
    require(clip.draw(view,underlay) && prepared==1, "No match for "+clip.key);
    require(clip.last_x==x0 && clip.last_y==y0 && clip.last_scale==scale,
            "Wrong movie rectangle "+clip.key);
    U32 behind = inset ? 0x123456u : 0u;
    require(view.row(480)[640]==behind && view.row(481)[641]==behind &&
            view.row(482)[642]!=behind, "Overlay changed "+clip.key);
    if (x0>0 || y0>0) require(output[0]==behind, "Lost console border "+clip.key);
    int sourceX = (321-x0)*(4/scale);
    int sourceY = (241-y0)*(4/scale);
    require(view.row(482)[642]==clip.high.pixels[sourceY*clip.high.w+sourceX],
            "Wrong sample "+clip.key);
    clip.history.clear();
}

static void movies(const onh::Archive &game, const fs::path &root, bool all) {
    unsigned n=0, total=0, decoded=0;
    Picture pic;
    std::set<std::pair<int,int>> formats;
    std::vector<onh::Entry> entries;
    for (auto &e:game.entries()) if (e.type==10 && e.mode!=101) entries.push_back(e);
    std::sort(entries.begin(),entries.end(),[](const auto &a,const auto &b){ return a.size > b.size; });
    for (auto &e:entries) {
        auto id=key(e.id);
        std::ifstream input(game.file(e),std::ios::binary);
        input.seekg(e.offset);
        require(read_text(input,4)=="SMK2","Unexpected source "+id);
        int w=int(read_le(input,4)), h=int(read_le(input,4));
        unsigned count=read_le(input,4);
        require(w>=16 && h>=16 && w<=640 && h<=480 && count>0,"Bad dimensions "+id);
        Clip clip;
        clip.w=w; clip.h=h; clip.key=id;
        clip.film=std::make_unique<Avi>(root/"movies"/(id+".avi"));
        require(clip.film->count()==count,"Packet count mismatch "+id);
        if (all) clip.film->start_playback();
        for (unsigned split : clip.film->splits()) {
            require(split>0 && split<count && clip.film->frame(split-1,w*4,h*4,pic)
                    && clip.film->frame(split,w*4,h*4,pic), "OpenDML continuation "+id);
            std::cout << "PASS " << id << " split at zero-based frame " << split
                      << " of " << count << std::endl;
        }
        if (formats.emplace(w,h).second) {
            layout(clip,(640-2*w)/2,(480-2*h)/2,2);
            layout(clip,71,112,1);
        }
        for (unsigned i=0;i<count;++i) {
            if (!all && i!=0 && i!=count/2 && i+1!=count) continue;
            require(clip.film->frame(i,w*4,h*4,pic),"Decode failed "+id+" at "+std::to_string(i));
            ++decoded;
        }
        ++n;
        total+=count;
        if (n<20 || n%25==0) std::cout << n << " movies, " << decoded << " frames decoded" << std::endl;
    }
    require(n==551 && total==55273 && formats.size()==3,"Unexpected US movie inventory");
    std::cout << "PASS " << n << " movie tables, " << total << " packets, " << decoded
              << " decoded, " << formats.size()*2 << " synthetic display cases\n";
}

using Extents = std::map<std::string, std::pair<int,int>>;

static void textures(const fs::path &root, bool vertical, Extents &sizes) {
    auto dir=root/"graphics";
    std::ifstream in(dir/(vertical?"vertical.bin":"placements.bin"), std::ios::binary);
    require(read_text(in,4)==(vertical?"ONHV":"ONHP") && read_le(in,4)==1,"Missing placement index");
    std::ifstream data(dir/"raster.bin", std::ios::binary);
    unsigned png=0, dynamic=0, checked=0;
    Picture art;
    while(in.peek()!=EOF) {
        int w=int(read_le(in,2)), h=int(read_le(in,2));
        U64 offset=read_le(in,4);
        offset |= U64(read_le(in,4))<<32;
        auto p=read_le(in,2), len=read_le(in,1), markers=read_le(in,1);
        auto name=read_text(in,len);
        require(w>0 && w<=2048 && h>0 && h<=1024 && markers && markers<=32 && len && len<=64 &&
                name.find_first_not_of("0123456789ABCDEFHISTM-")==std::string::npos,
                "Bad placement data");
        require((p==0 || p==1024) && sizes.emplace(name,std::make_pair(w,h)).second,
                "Invalid or duplicated texture "+name);
        data.seekg(std::streamoff(offset+p));
        auto pixels=read_text(data,w*h);
        auto coverage=read_text(data,w*h);
        for (unsigned m=0; m<markers; ++m) {
            int x=int(read_le(in,2)), y=int(read_le(in,2));
            auto tag=read_text(in,8);
            require(x+(vertical?1:8)<=w && y+(vertical?8:1)<=h,"Marker outside "+name);
            for (int k=0; k<8; ++k) {
                int pos=y*w+x+k*(vertical?w:1);
                require(coverage[pos] && pixels[pos] && pixels[pos]==tag[k],"Bad marker "+name);
            }
            ++checked;
        }
        auto path=dir/"2x"/(name+(p?".png":".idx"));
        if (p) {
            require(p==1024 && art.decode(SDL_RWFromFile(path.string().c_str(),"rb"),2*w,2*h),
                    "Bad texture "+name);
            ++png;
        } else {
            require(fs::file_size(path)==16ull*w*h, "Bad live texture "+name);
            ++dynamic;
        }
    }
    require(png+dynamic>0,"No textured placements");
    std::cout << "PASS " << checked << (vertical?" vertical":" horizontal")
              << " markers, " << png << " indexed PNGs through SDL_image and "
              << dynamic << " live-palette texture sizes" << std::endl;
}

static void variants(const fs::path &root, const Extents &sizes) {
    auto dir=root/"graphics"/"rooms";
    if (!fs::is_directory(dir)) return;
    Picture art;
    unsigned count=0;
    for (const auto &room:fs::directory_iterator(dir)) {
        if (!room.is_directory() || room.is_symlink()) continue;
        auto bg=room.path().filename().string();
        require(sizes.count(bg) && sizes.at(bg)==std::make_pair(640,480),
                "Unknown room "+bg);
        for (const auto &item:fs::directory_iterator(room)) {
            auto path=item.path();
            if (item.is_symlink() || path.extension()!=".png") continue;
            auto name=path.stem().string();
            require(sizes.count(name),"Unknown variant "+name);
            auto [w,h]=sizes.at(name);
            require(art.decode(SDL_RWFromFile(path.string().c_str(),"rb"),w*2,h*2),
                    "Bad colour variant "+name);
            ++count;
        }
    }
    std::cout << "PASS " << count << " room-specific PNGs through SDL_image\n";
}

int main(int argc, char **argv) try {
    if (argc<3 || argc>4 || (argc==4 && std::string(argv[3])!="--all")) {
        std::cerr << "onh_verify_hd GAME_DIRECTORY HD_DIRECTORY [--all]\n";
        return 64;
    }
    SDL_SetMainReady();
    onh::Archive game;
    game.load_game(argv[1]);
    movies(game,argv[2],argc==4);
    Extents sizes;
    textures(argv[2],false,sizes);
    if (fs::exists(fs::path(argv[2])/"graphics"/"vertical.bin")) textures(argv[2],true,sizes);
    variants(argv[2],sizes);
    return 0;
} catch (const std::exception &e) {
    std::cerr << "onh_verify_hd: " << e.what() << '\n';
    return 1;
}
