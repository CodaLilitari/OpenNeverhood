#include "nh_lab.h"
#include "onh/archive.hpp"
#include "presenter.hpp"
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#endif

namespace fs = std::filesystem;
extern "C" void onh_counters(void);

static bool matches(const fs::path &p) {
    if (fs::file_size(p) != 810496) return false;
    std::vector<unsigned char> data(810496);
    std::ifstream input(p, std::ios::binary);
    if (!input.read(reinterpret_cast<char *>(data.data()), data.size())) return false;
    std::array<unsigned char, 32> hash{};
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE context = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    bool success = BCryptCreateHash(alg, &context, nullptr, 0, nullptr, 0, 0) >= 0
                && BCryptHashData(context, data.data(), (ULONG)data.size(), 0) >= 0
                && BCryptFinishHash(context, hash.data(), (ULONG)hash.size(), 0) >= 0;
    if (context) BCryptDestroyHash(context);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!success) return false;
#else
    unsigned count = 0;
    if (!EVP_Digest(data.data(), data.size(), hash.data(), &count, EVP_sha256(), nullptr)
        || count != hash.size()) return false;
#endif
    std::ostringstream hex;
    for (auto value : hash) hex << std::setfill('0') << std::hex << std::setw(2) << unsigned(value);
    return hex.str() == "82bf1e31ad6c811a4915f49da1a5ea841cc23b37b0ee212c6d90fddbba97d011";
}

static void finish() {
    onh_counters();
    report_presenter();
}

int main(int argc, char **argv) try {
    if (argc < 3 || argc > 4) {
        std::cout << "OpenNeverhood GAME_DIRECTORY USER_DIRECTORY [HD_DIRECTORY]\n"
                  << "Use the US Windows release with the seven BLBs beside NHC.EXE.\n";
        return argc == 2 && std::string(argv[1]) == "--help" ? 0 : 64;
    }
    auto dir = fs::canonical(argv[1]);
    if (!matches(dir / "NHC.EXE")) throw std::runtime_error("Expected the September 1996 US executable");
    auto user = fs::weakly_canonical(argv[2]);
    for (fs::path path = user; ; path = path.parent_path()) {
        if (path == dir || fs::exists(path / ".git"))
            throw std::runtime_error("Choose a separate user folder outside the game and Git");
        if (path == path.root_path()) break;
    }
    fs::create_directories(user);
    onh::Archive game;
    game.load_game(dir);
    if (game.unique() != 2748 || game.entries().size() != 2750)
        throw std::runtime_error("The retail bank inventory is incomplete or unsupported");
    for (const auto &e : game.entries()) if (e.mode == 101) (void)game.resolve(e.id);
    std::cerr << "[OpenNeverhood] US image verified, " << game.unique() << " active resources\n";
    static NhPresenter presenter{"OpenNeverhood", nullptr, nullptr, nullptr, finish};
    if (argc == 4) init_presenter(presenter, fs::canonical(argv[3]), game);
    return nh_main(argc, argv, &presenter);
} catch (const std::exception &e) {
    std::cerr << "OpenNeverhood: " << e.what() << '\n';
    return 1;
}
