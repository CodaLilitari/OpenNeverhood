#include "onh/archive.hpp"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>

using namespace onh;
namespace fs = std::filesystem;

static std::string hexid(uint32_t n) {
    std::ostringstream stream;
    stream << std::hex << std::uppercase << std::setfill('0') << std::setw(8) << n;
    return stream.str();
}

static void fresh_folder(const fs::path &base) {
    auto path = fs::weakly_canonical(base);
    for (auto here = path; ; here = here.parent_path()) {
        if (fs::exists(here / ".git")) throw std::runtime_error("Keep game data outside Git");
        if (here == here.root_path()) break;
    }
    if (!fs::create_directories(path)) throw std::runtime_error("Choose a new output directory");
}

struct Media {
    std::ofstream stream, index;
    int count{}, withPalette{}, empty{};
    std::uint64_t pixels{};

    void create(const fs::path &out) {
        stream.exceptions(std::ios::badbit | std::ios::failbit);
        index.exceptions(std::ios::badbit | std::ios::failbit);
        stream.open(out / "raster.bin", std::ios::binary);
        index.open(out / "raster.tsv", std::ios::binary);
        index << "name\tbank\tid\tclip\tframe\tevent\tticks\tx\ty\tdx\tdy\tw\th\tpalette\tdata\tactive\n";
    }

    void emit(const Archive &a, const Entry &e, const Raster &r, unsigned seq) {
        auto n = r.indices.size();
        if (n) { ++count; pixels += n; }
        else ++empty;
        if (!r.colors.empty()) ++withPalette;
        if (!stream.is_open()) return;
        auto bank = a.file(e).stem().string();
        auto id = hexid(e.id);
        auto clip = hexid(r.clip);
        auto name = bank + "-" + id;
        if (e.type == 4) name += "-" + clip + "-" + std::to_string(seq);
        index << name << '\t' << bank << '\t' << id << '\t' << (e.type==4 ? clip : "-") << '\t'
              << seq << '\t' << hexid(r.event) << '\t' << r.duration << '\t'
              << r.x << '\t' << r.y << '\t' << r.dx << '\t' << r.dy << '\t' << r.w << '\t'
              << r.h << '\t' << r.colors.size() << '\t' << stream.tellp() << '\t'
              << (a.find(e.id) == &e) << '\n';
        for (auto bytes : {&r.colors, &r.indices, &r.opacity})
            if (!bytes->empty()) stream.write(reinterpret_cast<const char *>(bytes->data()), bytes->size());
    }
};

static int export_sound(const Archive &archive, const fs::path &base) {
    fresh_folder(base);
    std::ofstream index;
    index.exceptions(std::ios::badbit | std::ios::failbit);
    index.open(base / "sounds.tsv", std::ios::binary);
    index << "name\tbank\tshift\trate\tframes\n";
    unsigned count = 0;
    std::uint64_t frames = 0;
    for (const auto &e : archive.entries()) {
        if ((e.type != 7 && e.type != 8) || e.mode == 101 || archive.find(e.id) != &e) continue;
        const auto name = (e.type == 7 ? "S-" : "M-") + hexid(e.id);
        auto pcm = sound_pcm(archive.read(e), e);
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(base / (name + ".pcm"), std::ios::binary);
        out.write(reinterpret_cast<const char *>(pcm.data()), pcm.size());
        out.close();
        index << name << '\t' << archive.file(e).filename().string() << '\t'
              << unsigned(e.extra_byte) << "\t22050\t" << pcm.size() / 2 << '\n';
        frames += pcm.size() / 2;
        ++count;
    }
    index.close();
    std::cout << count << " active sounds and music tracks, " << frames << " mono frames\n";
    return count ? 0 : 1;
}

int main(int argc, char **argv) try {
    const bool sounds = argc == 4 && std::string(argv[2]) == "--sound";
    if (argc != 2 && argc != 3 && !sounds) {
        std::cerr << "onh_assets GAME_DIRECTORY [NEW_PRIVATE_EXPORT_DIRECTORY]\n"
                     "onh_assets GAME_DIRECTORY --sound NEW_PRIVATE_SOUND_DIRECTORY\n";
        return 64;
    }
    Archive archive;
    archive.load_game(argv[1]);
    if (sounds) return export_sound(archive, argv[3]);
    Media media;
    std::ofstream movies;
    if (argc == 3) {
        fresh_folder(argv[2]);
        media.create(argv[2]);
        movies.exceptions(std::ios::badbit | std::ios::failbit);
        movies.open(fs::path(argv[2]) / "movies.tsv", std::ios::binary);
        movies << "id\tbank\toffset\tsize\n";
    }
    unsigned stills = 0, animations = 0, aliases = 0, clips = 0, errors = 0;
    for (const auto &e : archive.entries()) try {
        if (e.mode == 101) { ++aliases; (void)archive.resolve(e.id); continue; }
        if (e.type == 10) {
            if (movies.is_open()) movies << hexid(e.id) << '\t' << archive.file(e).stem().string()
                                         << '\t' << e.offset << '\t' << e.size << '\n';
            ++clips;
        } else if (e.type == 2) {
            media.emit(archive, e, bitmap(archive.read(e)), 0);
            ++stills;
        } else if (e.type == 4) {
            std::map<uint32_t, unsigned> counters;
            auto frames = animation(archive.read(e));
            for (const auto &r : frames)
                media.emit(archive, e, r, counters[r.clip]++);
            ++animations;
        } else if (e.type == 3 && media.index.is_open()) {
            Raster palette;
            palette.colors = archive.read(e);
            media.emit(archive, e, palette, 0);
        }
    } catch (const std::exception &ex) {
        if (errors++ < 20) std::cerr << archive.file(e).filename() << ' ' << hexid(e.id)
                                     << " type " << unsigned(e.type) << ' ' << ex.what() << '\n';
    }
    if (argc == 3) { media.index.close(); media.stream.close(); movies.close(); }
    std::cout << archive.entries().size() << " records, " << archive.unique() << " unique IDs, "
              << aliases << " redirects, " << clips << " movies\n"
              << stills << " bitmaps, " << animations << " animation banks, "
              << media.count << " nonempty rasters, " << media.pixels << " pixels, "
              << media.withPalette << " palettes, " << media.empty << " empty, "
              << errors << " errors\n";
    return errors ? 1 : 0;
} catch (const std::exception &ex) {
    std::cerr << ex.what() << '\n';
    return 1;
}
