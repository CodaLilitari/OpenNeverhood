#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <vector>

namespace onh {
using Bytes = std::vector<std::uint8_t>;

struct Entry {
    std::uint32_t id, timestamp, offset, packed, size;
    std::uint16_t extra;
    std::uint8_t type, mode;
    std::size_t bank;
    std::uint8_t extra_byte{};
};

class Archive {
public:
    void mount(const std::filesystem::path &file);
    void load_game(const std::filesystem::path &folder);
    const Entry *find(std::uint32_t id) const;
    const Entry &resolve(std::uint32_t id) const;
    Bytes read(const Entry &entry) const;
    const std::vector<Entry> &entries() const { return records_; }
    const std::filesystem::path &file(const Entry &e) const { return files_.at(e.bank); }
    std::size_t unique() const { return index_.size(); }
private:
    std::vector<std::filesystem::path> files_;
    std::vector<Entry> records_;
    std::map<std::uint32_t, std::size_t> index_;
};

struct Raster {
    std::uint16_t w{}, h{};
    std::int16_t x{}, y{}, dx{}, dy{};
    std::uint16_t duration{};
    std::uint32_t event{}, clip{};
    Bytes colors, indices, opacity;
};

std::uint16_t u16(const Bytes &, std::size_t);
std::uint32_t u32(const Bytes &, std::size_t);
Bytes sound_pcm(const Bytes &, const Entry &);
Raster bitmap(const Bytes &);
std::vector<Raster> animation(const Bytes &);
}
