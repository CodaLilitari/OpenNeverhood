# OpenNeverhood

A Windows and Linux port for owners of the September 1996 US Windows edition of *The Neverhood*. The original program runs its puzzles, animations and scene scripts. OpenNeverhood adds a native resource reader, timing and playback fixes, portable saves and optional restoration for the picture and sound.

**Playable through both endings on the tested route.** An automated Windows playthrough started with an empty profile, collected all 20 discs, opened the final door and followed both choices through the credits. See [the validation notes](docs/testing.md) for the test conditions and limits.

The [PCRecomp lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab) builds the original program locally from your disc using [sp00nznet's toolkit](https://github.com/sp00nznet/pcrecomp). OpenNeverhood is a hybrid port. Four native functions replace translated entries, and a fifth supplies a missing callback for riding a platform. The rest of the game still depends on the local translation.

**Bring your own copy.** Apart from the screenshots below, this repository contains no game imagery. You supply the original executable and banks. The public [HD packs are recipes](packs/README.md). Your translated game code, playable copy, rendered artwork, movies, sound and model weights stay local. This project is unaffiliated with the original developers and publishers.

## First run on Windows

**[Download Windows x64 Preview 1](https://github.com/CodaLilitari/OpenNeverhood/releases/download/v0.1.0-preview.1/OpenNeverhood-win64.zip)** · 69.8 MiB · [Release notes](https://github.com/CodaLilitari/OpenNeverhood/releases/tag/v0.1.0-preview.1) · [SHA-256](https://github.com/CodaLilitari/OpenNeverhood/releases/download/v0.1.0-preview.1/OpenNeverhood-win64.zip.sha256)

**Source update.** The [movie timing fix](docs/testing.md#movie-timing) is on the main branch for both Original and HD. The Preview 1 download predates this change. Existing saves and HD packs remain compatible.

The kit is unsigned. Use Windows 10 or 11 x64 with .NET Framework 4.8 and allow 1.1 GiB free after extraction. The optional HD downloads and disk requirements are listed in [Windows setup](docs/windows.md#build-only-the-hd-packs-you-want).

[![The OpenNeverhood disc workshop with a drop zone for the original game](docs/screenshots/setup.png)](docs/windows.md)

Extract the **Windows kit** to a writable folder and open `OpenNeverhood.exe`. Drop a BIN, CUE, ISO or ZIP on the disc reader, or select a mounted CD or complete game folder. **Set up and play** verifies all eight files, builds your player offline and tests the opening before activating it. [Windows setup, updates and saves](docs/windows.md) · [Make the kit from source](docs/windows.md#building-the-zip)

### Optional HD packs

After leaving the game, choose **Make HD packs**. Select any combination and review the download estimate. The launcher downloads tools and weights only with your approval. It creates each pack on your computer from the installed originals.

| Pack | Recipe |
| --- | --- |
| [Artwork](packs/graphics.json) | 8,192 graphics at 2× and 238 scene-specific colour variants |
| [Movies](packs/movies.json) | 551 movies at 4× with matching frame counts, cadence and decoded sound |
| [Sound](packs/sound.json) | 295 effects and voices, 34 music tracks and the audio from 103 movies |

[![Artwork, Movies and Sound with a choice of CPU or NVIDIA GPU](docs/screenshots/packs.png)](docs/windows.md#build-only-the-hd-packs-you-want)

The launcher can resume completed items. Choose **Original** to compare using the same saves. With picture and sound packs installed you can also turn off restored sound independently.

## Screenshots

Each row shows one presentation of the Windows x64 player, captured before and after the HD renderer. Select an image to see it at its actual resolution.

| Original · 640 × 480 | OpenNeverhood HD · 1280 × 960 |
| :---: | :---: |
| [![Klaymen reaches for the lever in the original first room](docs/screenshots/lever-original.png)](docs/screenshots/lever-original.png) | [![The same lever, character pose and clay walls in HD](docs/screenshots/lever-hd.png)](docs/screenshots/lever-hd.png) |
| [![The room with five hanging rings after loading a save](docs/screenshots/rings-original.png)](docs/screenshots/rings-original.png) | [![The same saved room with HD backgrounds and sprites](docs/screenshots/rings-hd.png)](docs/screenshots/rings-hd.png) |
| [![Original frame of the clay book in the opening film](docs/screenshots/book-original.png)](docs/screenshots/book-original.png) | [![The same opening film frame in HD](docs/screenshots/book-hd.png)](docs/screenshots/book-hd.png) |

The [gameplay replay](docs/testing.md) captured the approach to the lever and a reload of a save made in original mode. The last row is movie frame 286 of the opening book sequence. The screenshots illustrate the renderer. Rights in the depicted game remain with their owners.

## Building the player on Linux or Windows

1. [Build and test the core](docs/build.md#core-and-native-media-reader) without game data, or run [the companion lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab#reproduce) first to prepare the private game files.
2. [Build the player](docs/build.md) with the lab, decoder and SDL dependencies. Keep all generated files outside the source checkouts.
3. Run `OpenNeverhood GAME_DIRECTORY USER_DIRECTORY`. The first directory contains `NHC.EXE` and seven `.BLB` banks. Use a separate writable directory for [player state](docs/build.md#saves).
4. Optionally [make your own HD pack](docs/restoration.md) and append its folder as a third argument. The original game files stay in place. Add a [local sound pack](docs/sound.md) to hear the restored effects, voices, music and movie audio. Omit the third argument to return to the original picture and sound. The same tools can make a [local art gallery, movie playlists and a comparison slider](docs/restoration.md#watch-and-compare-locally).

Use the mouse for movement and interactions. Space advances skippable opening sequences. Escape opens the options menu. Press F11 or Alt+Enter to toggle fullscreen. F12 changes the scaling mode. The game keeps its original 640 × 480 coordinates in both display modes. In HD, the default scaler adjusts the final picture for the window size. Set `ONH_CLASSIC_SCALE=1` or `ONH_ORIGINAL_AUDIO=1` to compare either change independently.

The optional [test player and MCP server](docs/playtesting.md) can send inputs, compare original and HD views, measure mixer activity and resume from copies of saved games. They run separately from the normal player.

## How it works

The executable carries its own scene logic. The banks contain linked resources, bitmaps, palette data, sprite sequences, sound and Smacker streams. See [the archive reader](src/archive.cpp) and [the companion lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab) for the two sides of that boundary. [ScummVM's Neverhood engine](https://github.com/scummvm/scummvm/tree/598c2b575a5cc59b7c4f8c729bbf919af6dcec38/engines/neverhood) was a useful reference for the formats and is an existing way to play the game. OpenNeverhood builds directly against PCRecomp and SDL.

| Component | Current scope |
| --- | --- |
| [Core](src/core.c) | Little-endian sorted-prefix search with an unsorted tail, and integer rate/period conversion |
| [Dispatch integration](src/routines.c) | Resource search, frame timing, two kinds of finite worker jobs and a platform callback |
| [Save files](src/savefile.c) | Large slot records, consistent menu order across restarts and replacement only after a successful write |
| [Movie seeking](src/seek.c) | A bounded cache of indexed frames and palettes for puzzles that repeatedly seek within a movie |
| [Windows launcher](docs/windows.md) | Disc import, local translation and compilation, HD recipes, file verification and separate saves |
| [Media](src/assets.cpp) | Read all seven US banks, follow aliases, decode DCL and sparse runs, export animation events, timing and coverage |
| [Restoration](docs/restoration.md) | Owner-local Real-ESRGAN, 2× artwork, 4× movies, original frame cadence and verified PCM |
| [Presenter](src/presenter.cpp) | 1280 × 960 scene, live palettes, verified cutouts, per-frame movie matching and fallback to original pixels |
| [Display](src/scaler.c) | Coverage filtering on reduction, bounded cubic enlargement and a direct path at native HD size |
| [Sound](docs/sound.md) | Local PCM export, optional high-frequency restoration, 48 kHz listening masters and a 44.1 kHz mixer pack |

## Evidence and limits

The [project manifest](.recomp.json) lists the current status and SHA-1 checksums for `NHC.EXE` and the seven game banks. It follows the [recomp.board specification](https://recomp.fyi/spec).

The supported executable is 810,496 bytes with SHA-256 `82bf1e31ad6c811a4915f49da1a5ea841cc23b37b0ee212c6d90fddbba97d011`. The US inventory contains 2,750 entries, 2,748 active IDs, 84 redirects, 1,379 bitmap resources, 287 animation banks and 551 movies.

* The portable implementation and the compiled dispatch both matched an x86 reference for 6,581 searches and 1,000 clock round trips. Those checks cover the selected routines.
* A local export yielded 8,192 nonempty graphics. The optional movie pipeline produced 55,273 frames across 551 clips. All 103 sound-bearing clips passed a decoded audio hash comparison. All 432 sound IDs passed mixer readback, including two kept on the resampling path. Coverage of generated files differs from coverage during play.
* The Windows x64 player bound all 129 imports. The [playtest route](docs/testing.md) spans nine fresh processes with 150 source-image checks, 20 saved slots and two branches from the same final save. The test player uses a synthetic clock. Separate real-time checks exercise the regular executable.
* The renderer infers placements from the original view. Similar poses can share markers. Unrecognized graphics, heavily clipped sprites, overlays and palette effects may stay at original resolution. A successful route cannot rule out problems in other puzzle states, timings or hardware configurations. [Compare both views locally](docs/restoration.md#watch-and-compare-locally).

For the original baseline's static coverage and unresolved translation cases, see [the lab's measurements](https://github.com/CodaLilitari/neverhood-pcrecomp-lab#reference-run). Contributions should include a small reproducible test or an owner-local validation procedure. Please keep retail bytes, generated game code and captures out of issues and pull requests.

## Credits and license

Andrei Kiralv and Coda Lilitari (via OpenAI Codex). Thanks to sp00nz for [PCRecomp](https://github.com/sp00nznet/pcrecomp), Vespera for the [OpenHellbender Smacker decoder](https://github.com/CodaLilitari/pcrecomp/blob/461e7a84901e1c16ccbab0172334dad1c8f4198e/runtime/win32hle/smack.c), Mark Adler for [blast](https://github.com/madler/zlib/tree/da607da739fa6047df13e66a2af6b8bec7c2a498/contrib/blast), the ScummVM team for format research, xinntao for [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) and the [FlashSR](https://github.com/jakeoneijk/FlashSR_Inference) team for the audio model. Red and Vespera’s earlier work with Coda on Jedi Knight and Mysteries of the Sith informed the audio comparisons. [OpenHellbender](https://github.com/CodaLilitari/OpenHellbender) and [OpenOutwars](https://github.com/CodaLilitari/OpenOutwars) informed the project structure. The launcher follows the owner-supplied setup pattern of [OpenMKSF](https://github.com/CodaLilitari/OpenMKSF), with [new artwork](setup/ARTWORK.md) created for this project.

Original project source uses the [Apache License 2.0](LICENSE) with the [AI Attribution Addendum](LICENSE-ADDENDUM.md) and [NOTICE](NOTICE). Third-party libraries, models and original game content remain under their own terms.
