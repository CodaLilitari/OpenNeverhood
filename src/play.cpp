#include "nh_lab.h"
#include "onh/archive.hpp"
#include "presenter.hpp"
#include "sound.h"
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
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
extern "C" {
#include "seek.h"
void onh_counters(void);
void onh_audio_summary(void);
void onh_audio_catalog(uint32_t (*lookup)(int64_t));
}

// Hold an OS lock for the life of a player instance. The empty file can
// outlive a crash. Its presence alone never prevents a future startup.
class ProfileLock {
#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE;
#else
    int file = -1;
#endif
public:
    explicit ProfileLock(const fs::path &profile) {
        auto path = profile / ".onh.lock";
#ifdef _WIN32
        file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
        if (file != INVALID_HANDLE_VALUE) return;
#else
        file = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (file >= 0) {
            if (flock(file, LOCK_EX | LOCK_NB) == 0) return;
            close(file);
        }
#endif
        throw std::runtime_error("User folder is in use or cannot be written. "
                                 "Close other players or choose a different user folder.");
    }
    ProfileLock(const ProfileLock &) = delete;
    ProfileLock &operator=(const ProfileLock &) = delete;
    ~ProfileLock() {
#ifdef _WIN32
        CloseHandle(file);
#else
        close(file);
#endif
    }
};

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
    onh_report_seeks();
    onh_audio_summary();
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
    const auto pack = argc == 4 ? fs::canonical(argv[3]) : fs::path{};
    if (!argv[2][0]) throw std::runtime_error("Missing user folder");
    auto user = fs::weakly_canonical(fs::absolute(argv[2]));
    for (fs::path path = user; ; path = path.parent_path()) {
        if ((fs::exists(path) && (fs::equivalent(path, dir) ||
             (!pack.empty() && fs::equivalent(path, pack)))) || fs::exists(path / ".git"))
            throw std::runtime_error("Choose a user folder outside the game, HD pack and Git");
        if (path == path.root_path()) break;
    }
    onh::Archive game;
    game.load_game(dir);
    if (game.unique() != 2748 || game.entries().size() != 2750)
        throw std::runtime_error("The retail bank inventory is incomplete or unsupported");
    for (const auto &e : game.entries()) if (e.mode == 101) (void)game.resolve(e.id);
    std::cerr << "[OpenNeverhood] US image verified, " << game.unique() << " active resources\n";
    static NhPresenter presenter{"OpenNeverhood", nullptr, nullptr, nullptr, finish};
    if (argc == 4) {
        init_presenter(presenter, pack, game);
        if (!std::getenv("ONH_ORIGINAL_AUDIO") &&
            onh_sound_open((pack / "sound.onh").u8string().c_str()))
            onh_audio_catalog(movie_key);
    }
    fs::create_directories(user);
    ProfileLock lock(user);
    return nh_main(argc, argv, &presenter);
} catch (const std::exception &e) {
    std::cerr << "OpenNeverhood: " << e.what() << '\n';
    return 1;
}
