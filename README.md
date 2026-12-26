# OpenNeverhood

An experimental Windows and Linux port for owners of the September 1996 US Windows edition of *The Neverhood*. The game still runs its own puzzles, animation state and scene scripts. OpenNeverhood couples that code to a portable resource reader, a native implementation of the resource search and frame clock, and an optional HD renderer.

The [PCRecomp lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab) builds the original program locally from your disc using [sp00nznet's toolkit](https://github.com/sp00nznet/pcrecomp). OpenNeverhood uses that baseline for code that has not yet been ported. Three native functions currently replace translated entries. This is an early hybrid port. A complete independent engine and end-to-end game compatibility remain open work.

**Bring your own copy.** Apart from the screenshots below, this repository contains no game imagery. You supply the original executable and banks. The translated code, playable build, movies, audio, HD pack and model weights stay local. This project is unaffiliated with the original developers and publishers.

## Screenshots

Each row shows one presentation of the Windows x64 player, captured before and after the HD renderer. Select an image to see it at its actual resolution.

| Original · 640 × 480 | OpenNeverhood HD · 1280 × 960 |
| :---: | :---: |
| [![Klaymen reaches for the lever in the original first room](docs/screenshots/lever-original.png)](docs/screenshots/lever-original.png) | [![The same lever, character pose and clay walls in HD](docs/screenshots/lever-hd.png)](docs/screenshots/lever-hd.png) |
| [![The room with five hanging rings after loading a save](docs/screenshots/rings-original.png)](docs/screenshots/rings-original.png) | [![The same saved room with HD backgrounds and sprites](docs/screenshots/rings-hd.png)](docs/screenshots/rings-hd.png) |
| [![Original frame of the clay book in the opening film](docs/screenshots/book-original.png)](docs/screenshots/book-original.png) | [![The same opening film frame in HD](docs/screenshots/book-hd.png)](docs/screenshots/book-hd.png) |

The [gameplay replay](docs/testing.md) captured the approach to the lever and a reload of a save made in original mode. The last row is movie frame 286 of the opening book sequence. The screenshots illustrate the renderer. Rights in the depicted game remain with their owners.

## Getting started

1. [Build and test the core](docs/build.md#core-and-native-media-reader) without game data, or run [the companion lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab#reproduce) first to prepare the private game files.
2. [Build the player](docs/build.md) with the lab, decoder and SDL dependencies. Keep all generated files outside the source checkouts.
3. Run `OpenNeverhood GAME_DIRECTORY USER_DIRECTORY`. The first directory contains `NHC.EXE` and seven `.BLB` banks. Use a separate writable directory for player state.
4. Optionally [make your own HD pack](docs/restoration.md) and append its folder as a third argument. The original game files stay in place. Omit the third argument to return to the original presentation. The same tools can make a [local art gallery, movie playlists and a comparison slider](docs/restoration.md#watch-and-compare-locally).

Use the mouse for movement and interactions. Space advances skippable opening sequences. Escape opens the options menu. Press F11 or Alt+Enter to toggle fullscreen. F12 changes the scaling mode. The game keeps its original 640 × 480 coordinates in both display modes.

## How it works

The executable carries its own scene logic. The banks contain linked resources, bitmaps, palette data, sprite sequences, sound and Smacker streams. See [the archive reader](src/archive.cpp) and [the companion lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab) for the two sides of that boundary. [ScummVM's Neverhood engine](https://github.com/scummvm/scummvm/tree/598c2b575a5cc59b7c4f8c729bbf919af6dcec38/engines/neverhood) was a useful reference for the formats and is an existing way to play the game. OpenNeverhood builds directly against PCRecomp and SDL.

| Component | Current scope |
| --- | --- |
| [Core](src/core.c) | Little-endian sorted-prefix search with an unsorted tail, and integer rate/period conversion |
| [Dispatch integration](src/routines.c) | Three entry points, retaining the translated bodies for internal alias entry |
| [Media](src/assets.cpp) | Read all seven US banks, follow aliases, decode DCL and sparse runs, export animation events, timing and coverage |
| [Restoration](docs/restoration.md) | Owner-local Real-ESRGAN, 2× artwork, 4× movies, original frame cadence and verified PCM |
| [Presenter](src/presenter.cpp) | 1280 × 960 output, original hit testing, live palettes, per-frame movie matching and fallback to original pixels |

## Evidence and limits

The [project manifest](.recomp.json) lists the current status and SHA-1 checksums for `NHC.EXE` and the seven game banks. It follows the [recomp.board specification](https://recomp.fyi/spec).

The supported executable is 810,496 bytes with SHA-256 `82bf1e31ad6c811a4915f49da1a5ea841cc23b37b0ee212c6d90fddbba97d011`. The US inventory contains 2,750 entries, 2,748 active IDs, 84 redirects, 1,379 bitmap resources, 287 animation banks and 551 movies.

* The portable implementation and the compiled dispatch both matched an x86 reference for 6,581 searches and 1,000 clock round trips. Those checks cover the selected routines.
* A local export yielded 8,192 nonempty graphics. The optional movie pipeline produced 55,273 frames across 551 clips. All 103 sound-bearing clips passed a decoded audio hash comparison. Coverage of generated files differs from coverage during play.
* The Windows x64 player bound all 129 imports. A headless run rendered the opening movie and the first room, then accepted clicks to wake the character and walk toward the lever. The lever and doorway led to the five-ring room. A save made in original mode opened in a new Windows process with HD enabled, and the Linux build loaded the same save. See [runtime checks](docs/testing.md) and [how to compare the two views](docs/restoration.md#watch-and-compare-locally).
* The renderer infers placements from the original view. Similar poses can share markers. Unrecognized graphics, heavily clipped sprites, overlays and palette effects may stay at original resolution. The first two rooms and one save slot are a limited sample. Later puzzles, long saves and the endings are unverified.

For the original baseline's static coverage and unresolved translation cases, see [the lab's measurements](https://github.com/CodaLilitari/neverhood-pcrecomp-lab#reference-run). Contributions should include a small reproducible test or an owner-local validation procedure. Please keep retail bytes, generated game code and captures out of issues and pull requests.

## Credits and license

Andrei Kiralv and Coda Lilitari (via OpenAI Codex). Thanks to sp00nz for [PCRecomp](https://github.com/sp00nznet/pcrecomp), Vespera for the [OpenHellbender Smacker decoder](https://github.com/CodaLilitari/pcrecomp/blob/461e7a84901e1c16ccbab0172334dad1c8f4198e/runtime/win32hle/smack.c), Mark Adler for [blast](https://github.com/madler/zlib/tree/da607da739fa6047df13e66a2af6b8bec7c2a498/contrib/blast), the ScummVM team for format research and xinntao for [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN). [OpenHellbender](https://github.com/CodaLilitari/OpenHellbender) and [OpenOutwars](https://github.com/CodaLilitari/OpenOutwars) informed the project structure.

Original project source uses the [Apache License 2.0](LICENSE) with the [AI Attribution Addendum](LICENSE-ADDENDUM.md) and [NOTICE](NOTICE). Third-party libraries, models and original game content remain under their own terms.
