#include "onh/core.h"
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using Row = std::array<unsigned char, 12>;

static void set_id(Row &row, uint32_t id) {
    for (int j = 0; j < 4; ++j) row[j] = static_cast<unsigned char>(id >> (8*j));
}

int main(int argc, char **argv) {
    std::vector<Row> rows(5);
    uint32_t example[] = {1, 0x80000000u, 0xFFFFFFFFu, 6, 2};
    for (size_t i = 0; i < rows.size(); ++i) set_id(rows[i], example[i]);
    for (size_t i = 0; i < rows.size(); ++i)
        if (onh_find(rows.data(), sizeof(Row), rows.size(), 3, example[i]) != (ptrdiff_t)i)
            return 1;
    if (onh_find(rows.data(), 12, 5, 3, 9) != -1 || onh_find(nullptr, 12, 0, 0, 9) != -1 ||
        onh_find(rows.data(), 2, 5, 3, 1) != -1 || onh_find(rows.data(), 12, 5, 9, 1) != -1 ||
        onh_period(15) != 66 || onh_rate(66) != 15 || onh_period(0) != 0 || onh_rate(0) != 0)
        return 2;
    if (argc == 1) { std::cout << "PASS synthetic index and clock\n"; return 0; }
    if (argc != 2) return 64;
    std::ifstream f(argv[1]);
    if (!f) return 66;
    unsigned sorted = 0, searches = 0, timers = 0;
    std::string tag;
    rows.clear();
    while (f >> tag) {
        if (tag == "table") {
            unsigned n;
            if (!(f >> n >> sorted) || n > 65535 || sorted > n) return 65;
            rows.resize(n);
            for (auto &row : rows) {
                uint32_t key;
                if (!(f >> key)) return 65;
                set_id(row, key);
            }
        } else if (tag == "lookup") {
            uint32_t key;
            int expected;
            if (!(f >> key >> expected)) return 65;
            if (onh_find(rows.data(), sizeof(Row), rows.size(), sorted, key) != expected) {
                std::cerr << "Lookup discrepancy " << searches << '\n';
                return 3;
            }
            ++searches;
        } else if (tag == "rate") {
            uint32_t rate, period, actual;
            if (!(f >> rate >> period >> actual)) return 65;
            if (onh_period(rate) != period || onh_rate(period) != actual) return 4;
            ++timers;
        } else return 65;
    }
    if (!f.eof() || !searches || timers != 1000) return 65;
    std::cout << "PASS native OpenNeverhood " << searches << " searches, "
              << timers << " clock round trips\n";
}
