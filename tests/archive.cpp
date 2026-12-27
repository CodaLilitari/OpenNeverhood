/* Synthetic data only. No game disc, toolkit or case file is required. */
#include "onh/archive.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace onh;
namespace fs = std::filesystem;
static void put(Bytes &data, size_t offset, unsigned n, unsigned bytes=2) {
    for (unsigned i=0; i<bytes; ++i) data.at(offset+i) = std::uint8_t(n >> (i*8));
}
static void expect(bool condition, const char *name) {
    if (!condition) throw std::runtime_error(name);
}
template<class F> static void invalid(F action, const char *name) {
    try { action(); } catch (const std::runtime_error &) { return; }
    throw std::runtime_error(name);
}

static void sound() {
    Entry e{};
    e.type = 7;
    invalid([&]{ sound_pcm({1},e); }, "missing sound extension");
    e.extra = 1;
    e.extra_byte = 6;
    expect(sound_pcm({255,2,255,128},e) == Bytes({192,255,64,0,0,0,0,224}), "signed delta");
    e.type = 8;
    e.extra_byte = 8;
    expect(sound_pcm({127,1,127,1},e) == Bytes({0,127,0,128,0,255,0,0}), "modular sum");
    e.extra_byte = 255;
    expect(sound_pcm({1,2},e) == Bytes({1,2}), "raw PCM");
    invalid([&]{ sound_pcm({1},e); }, "odd PCM");
    e.extra_byte = 9;
    invalid([&]{ sound_pcm({1},e); }, "invalid shift");
}

static void bitmaps() {
    Bytes aligned = {22,0, 3,0, 2,0, 252,255, 5,0, 0,1,2,123, 9,8,7,211};
    auto b = bitmap(aligned);
    expect(b.w==3 && b.h==2 && b.x==-4 && b.y==5, "bitmap geometry");
    expect(b.indices==Bytes({0,1,2,9,8,7}) && b.opacity==Bytes(6,255), "row alignment");
    aligned.pop_back();
    invalid([&]{ bitmap(aligned); }, "truncated aligned row");
    Bytes encoded = {19,0, 5,0, 3,0, 2,0,1,0, 1,0,2,0,9,8, 0,0,3,0,5,4,3, 0,0,0,0};
    b = bitmap(encoded);
    expect(b.indices==Bytes({0,9,8,0,0, 5,4,3,0,0, 0,0,0,0,0}), "sparse runs");
    expect(b.opacity==Bytes({0,255,255,0,0, 255,255,255,0,0, 0,0,0,0,0}), "opacity");
    put(encoded,10,4);
    invalid([&]{ bitmap(encoded); }, "run past right edge");
    put(encoded,6,4);
    invalid([&]{ bitmap(encoded); }, "run past bottom edge");
}

static void animations() {
    Bytes data(20+32+10,0);
    put(data,0,1); put(data,2,20); put(data,4,52,4);
    put(data,12,0x98765432,4); put(data,16,1);
    put(data,20,0x12345678,4); put(data,24,6);
    put(data,26,0xffff); put(data,28,7); put(data,30,4); put(data,32,1);
    put(data,34,9); put(data,36,0xfffe);
    put(data,52,1); put(data,54,1); put(data,56,2); put(data,58,2);
    data[60]=23; data[61]=45;
    auto a = animation(data);
    expect(a.size()==1 && a[0].clip==0x98765432 && a[0].event==0x12345678, "clip and event");
    expect(a[0].duration==6 && a[0].x==-1 && a[0].y==7 && a[0].dx==9 && a[0].dy==-2,
           "animation timing and origin");
    expect(a[0].indices==Bytes({0,0,23,45}), "animation pixels");
    put(data,48,0xffffffffu,4);
    invalid([&]{ animation(data); }, "invalid pixel offset");
    put(data,2,0xffff);
    invalid([&]{ animation(data); }, "invalid frame offset");
}

struct Scratch {
    fs::path dir;
    Scratch() {
        for (auto path = fs::current_path(); ; path = path.parent_path()) {
            if (fs::exists(path / ".git"))
                throw std::runtime_error("Run the archive test from an external build directory");
            if (path == path.root_path()) break;
        }
        dir = fs::current_path() / ("fixture-" +
              std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (!fs::create_directory(dir)) throw std::runtime_error("fixture directory exists");
    }
    ~Scratch() {
        std::error_code ignored;
        for (auto file : {"first.blb","second.blb","short.blb"})
            fs::remove(dir/file, ignored);
        fs::remove(dir, ignored);
    }
    fs::path write(const char *name, const Bytes &bytes) {
        auto path = dir/name;
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()),bytes.size());
        out.close();
        if (!out) throw std::runtime_error("cannot write fixture");
        return path;
    }
};

static void banks() {
    Scratch test;
    Bytes data(16+4*24+2, 0);
    put(data,0,0x02004940,4); put(data,4,7); put(data,8,unsigned(data.size()),4);
    put(data,12,4,4);
    for (int i=0;i<4;++i) {
        auto record=32+20*i;
        put(data,16+4*i,i+101,4);
        data[record] = 2;
        data[record+1] = i==0 ? 1 : 101;
        put(data,record+4,42,4); put(data,record+8,112,4);
        put(data,record+12,i==0 ? 2 : i==1 ? 101 : i==2 ? 104 : 103,4);
        put(data,record+16,2,4);
    }
    data[112]=12; data[113]=34;
    Archive a;
    a.mount(test.write("first.blb",data));
    expect(a.unique()==4 && a.read(a.resolve(102))==Bytes({12,34}),"alias to stored record");
    invalid([&]{ a.resolve(104); }, "redirect cycle");
    invalid([&]{ a.resolve(456); }, "unknown ID");
    put(data,36,43,4);
    data[112]=78;
    a.mount(test.write("second.blb",data));
    expect(a.entries().size()==8 && a.unique()==4 && a.read(*a.find(102))==Bytes({78,34}),
           "newer bank overrides old entry through alias");
    data.pop_back();
    invalid([&]{ a.mount(test.write("short.blb",data)); }, "bad bank size");
    expect(a.entries().size()==8, "failed mount changed archive");
}

int main() try {
    bitmaps();
    animations();
    banks();
    sound();
    std::cout << "PASS bitmap, animation, sound, archive and redirect fixtures\n";
} catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
