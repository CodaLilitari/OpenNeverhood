# Building from an owner-supplied disc

For the Windows launcher, see [one-time setup](windows.md) or [building the portable ZIP](windows.md#building-the-zip). The steps here build the complete player for local development.

Choose an external workspace. Give OpenNeverhood, the [lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab), and [PCRecomp](https://github.com/sp00nznet/pcrecomp) their own sibling checkouts. Keep builds, caches, local media and user data in sibling directories outside those checkouts. Don't distribute a game build or generated translation.

## Core and native media reader

The core needs CMake 3.20+, C11 and C++17. It has no game or toolkit dependency. Use Ninja in these examples. From the workspace root, run the following.

```sh
src="$PWD/OpenNeverhood"
cmake -S "$src" -B core -G Ninja
cmake --build core --parallel 1
ctest --test-dir core --output-on-failure
```

The optional archive reader uses Mark Adler's [blast](https://github.com/madler/zlib/tree/da607da739fa6047df13e66a2af6b8bec7c2a498/contrib/blast) for PKWARE DCL data. Fetch both files with their embedded notices.

```sh
mkdir -p blast
pin=da607da739fa6047df13e66a2af6b8bec7c2a498
for name in blast.c blast.h
do
  curl -fLsS "https://raw.githubusercontent.com/madler/zlib/$pin/contrib/blast/$name" -o "blast/$name"
done
cmake -S "$src" -B core -DBLAST_DIR="$PWD/blast"
cmake --build core --parallel 1
ctest --test-dir core --output-on-failure
```

With tests enabled the core also checks save handling and the movie seek cache. The optional reader adds tests for padded bitmaps, sparse runs, animation timing, redirected resources and newer-bank precedence. The same configuration works with a Visual Studio x64 developer prompt and Ninja using equivalent absolute paths.

## Prepare the original program

Follow [the lab's reproduce and host instructions](https://github.com/CodaLilitari/neverhood-pcrecomp-lab#reproduce) in the same workspace, including the optional decoder download. Keep the original executable and all seven banks together. The following commands assume the paths below.

| Path | Contents |
| --- | --- |
| `neverhood-pcrecomp-lab/` | Companion project |
| `pcrecomp/` | sp00nznet at `d0e6a59009a848c38bd60d86f5de25010b472ce4` |
| `decoder/` | [Vespera's separate Smacker source and MIT license](https://github.com/CodaLilitari/pcrecomp/tree/461e7a84901e1c16ccbab0172334dad1c8f4198e) |
| `private/` | `baseline.json`, `lift/` and the optional `cases.txt` produced by the lab |
| `retail/` | `NHC.EXE` and `A`, `C`, `HD`, `I`, `M`, `S`, `T` banks with extension `.BLB` |
| `user/` | Writable local state, separate from the game and source |
| `HD/` | Optional, created by [the restoration tools](restoration.md) |

Check the native code against the retail cases without running game logic.

```sh
cmake -S "$src" -B core -DONH_CASES="$PWD/private/cases.txt" -DONH_GAME="$PWD/retail"
cmake --build core --parallel 1
ctest --test-dir core --output-on-failure
core/onh_assets retail
```

## Linux player

Install Clang, pkg-config, the OpenSSL development package and development libraries for SDL2, SDL2_ttf and SDL2_image. Run these commands from Bash in the external workspace. Leave out the optional HD argument to use the original artwork.

```sh
lab="$PWD/neverhood-pcrecomp-lab"
options=(-G Ninja -DONH_LAB="$lab" -DPCRECOMP="$PWD/pcrecomp"
         -DBASELINE="$PWD/private" -DSMACK_SOURCE="$PWD/decoder"
         -DBLAST_DIR="$PWD/blast" -DONH_GAME="$PWD/retail"
         -DONH_CASES="$PWD/private/cases.txt" -DCMAKE_CXX_FLAGS=-O2)
cmake -S "$src" -B native "${options[@]}" \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_C_FLAGS="-O0 -fwrapv -fno-strict-aliasing"
cmake --build native --parallel 1
ctest --test-dir native --output-on-failure
native/lab/verify_calls private/cases.txt
native/OpenNeverhood retail user
```

For a headless run set `SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy NH_HEADLESS=1 NH_FRAMES=575 NH_INPUT="$lab/tests/wake.txt" NH_CAPTURE="$PWD/test.ppm" ONH_TRACE=1` in the environment of `native/OpenNeverhood retail user HD`. Use a fresh capture path. Set `NH_CAPTURE_SOURCE` to a second fresh PPM filename to capture the original pixels alongside the HD output, and set `NH_AUDIO_STATS=1` to check the mixer. Input is indexed by presentations. The game still uses its own timer, so the last pose can vary. A line beginning with `[hd]` shows an actual replacement. A prepared movie or an indexed texture alone does not establish that it appeared.

## Windows x64 player from Linux or WSL

Use the POSIX variant of MinGW-w64 for x86_64. Download the MinGW development ZIPs for [SDL2 2.32.10](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10), [SDL2_ttf 2.24.0](https://github.com/libsdl-org/SDL_ttf/releases/tag/release-2.24.0) and [SDL2_image 2.8.12](https://github.com/libsdl-org/SDL_image/releases/tag/release-2.8.12). Merge each archive's `x86_64-w64-mingw32` prefix under `mingw64/` so that `mingw64/include/SDL2/SDL.h` exists. Use the `options` array above in the same Bash session.

```sh
cmake -S "$src" -B win "${options[@]}" \
  -DCMAKE_TOOLCHAIN_FILE="$lab/cmake/mingw64.cmake" \
  -DSDL_PREFIX="$PWD/mingw64" \
  -DCMAKE_C_FLAGS="-O1 -fwrapv -fno-strict-aliasing"
cmake --build win --target OpenNeverhood verify_calls onh_parity onh_assets \
  onh_verify_hd onh_compositor onh_archive_test onh_saves onh_seeks \
  onh_scaler onh_sound_test --parallel 1
mkdir -p play
cp win/OpenNeverhood.exe mingw64/bin/SDL2{,_ttf,_image}.dll play/
cp "$(x86_64-w64-mingw32-gcc-posix -print-file-name=libwinpthread-1.dll)" play/
```

Run from a Windows command prompt in the external workspace.

```bat
play\OpenNeverhood.exe retail user
play\OpenNeverhood.exe retail user HD
```

See [player validation](testing.md) for local tests and [restoration](restoration.md) to generate optional media. Use [the optional playtest driver](playtesting.md) for automated input, isolated saves and MCP. Build the test executable separately with `cmake --build win --target onh_session --parallel 1`. The Windows and Linux players themselves require neither a Python environment nor an MCP server.

## Saves

Run one player per user directory. Both display modes share `saves.ini` when pointed to the same folder. Choose a writable directory outside Git, the game and the HD pack. Close the game before copying a profile. The player holds an operating system lock on `.onh.lock` while running. An empty file may remain after exit. There is no need to remove it.

The player writes a complete sibling file before replacing `saves.ini`. A reported write failure preserves the previous file. Check free space and folder permissions. If the player exits with code 65, set aside a copy of the unreadable profile and try another directory. An older build may already have truncated a slot. Replacing the reader cannot restore missing bytes.

## What changes in a player build

CMake adapts copies in the external build directory. The PCRecomp checkout, the disc and the lab stay unchanged. The player replaces four translated entry points and supplies one additional platform callback. It also integrates a save reader and writer, display support for 8-bit surfaces, cached movie seeks and narrower diagnostic logging. A mismatch with the expected translation or host layout stops configuration. Use the pinned inputs above.
