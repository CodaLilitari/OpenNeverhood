# One-time setup on Windows

Use a 64-bit Windows 10 or 11 computer with .NET Framework 4.8. The launcher works with the **September 1996 US Windows** disc. This is an unsigned community preview. The [file list](../setup/disc-us.json) identifies the supported edition by size and SHA-256.

The Windows kit is a ZIP containing the launcher, a bundled compiler, Python, the native host, and three [restoration recipes](../packs). It has no translated game code or playable copy. A GitHub source archive contains the source for making that kit. See [Building the ZIP](#building-the-zip) if you start there.

## Play from your own copy

[Download the Windows x64 ZIP](https://github.com/CodaLilitari/OpenNeverhood/releases/download/v0.1.0-preview.1/OpenNeverhood-win64.zip) from [Preview 1](https://github.com/CodaLilitari/OpenNeverhood/releases/tag/v0.1.0-preview.1). You can check its [SHA-256](https://github.com/CodaLilitari/OpenNeverhood/releases/download/v0.1.0-preview.1/OpenNeverhood-win64.zip.sha256) in PowerShell with `Get-FileHash .\OpenNeverhood-win64.zip -Algorithm SHA256`.

1. Extract the whole kit to a short, writable folder such as `D:\Games\Neverhood`. Keep `OpenNeverhood.exe`, `Read me.txt` and the `app` folder together. Leave about 1.1 GiB free after extracting. Keep the kit and its data outside version control.
2. Open **OpenNeverhood.exe**. Drop your image on the outlined disc, browse, paste its path, or choose a folder.
3. Select **Set up and play**. This step is offline. It checks all eight files, translates the program, compiles the player on your PC and tests its opening screen in a separate profile. Setup switches to the new player after that test passes.
4. Use the mouse to move and interact. **Space** advances skippable sequences, **Esc** opens the game menu, **F11** toggles fullscreen and **F12** changes scaling. Saves work in Original and HD.

[![OpenNeverhood first run with the disc drop area](screenshots/setup.png)](screenshots/setup.png)

### Accepted sources

| What you have | Choose |
| --- | --- |
| ISO or single-track BIN | The image file |
| CUE and image | A single MODE1 track starting at index 01, 00:00:00. Keep its BIN or ISO beside it. |
| ZIP | One BIN or ISO inside the ZIP. A CUE is optional. |
| Mounted CD | The disc root containing `SETUP\NHC.EXE` and the `DATA` folder |
| Loose files | One folder with `NHC.EXE`, `A.BLB`, `C.BLB`, `HD.BLB`, `I.BLB`, `M.BLB`, `S.BLB` and `T.BLB` |

The importer reads only the needed game files. It never starts the original installer or changes the source. Different language editions, modified programs and partial hard-drive installs will fail the file checks. A complete installation keeps its own verified copy. Keep the disc or archive as a backup.

## Build only the HD packs you want

Exit the game and choose **Make HD packs**. Select one or more packs. Start with **Artwork** for a relatively small download. Choose CPU or NVIDIA GPU, review the estimate and select **Download and build**. The launcher asks before contacting PyPI, PyTorch, GitHub or Hugging Face for the [pinned tools, code and model weights](../setup/components.json). The game and the rendered media stay on your computer.

[![Select the artwork, movies and sound recipes and the processing device](screenshots/packs.png)](screenshots/packs.png)

| Pack | What the recipe uses | What you get |
| --- | --- | --- |
| [Artwork](../packs/graphics.json) | 8,192 graphics and 238 room palette combinations | 2× artwork, with the original silhouettes, scene colours and cursor position |
| [Movies](../packs/movies.json) | 551 Smacker clips, 55,273 frames | 4× films with the original timing and matching decoded sound |
| [Sound](../packs/sound.json) | 295 cues including voices, 34 music tracks, 103 film tracks | 48 kHz listening masters and a 44.1 kHz pack for the game mixer |

Allow about **35 GiB free and a 3.5 GiB download** for all three packs with CPU processing, or **40 GiB free and a 6.1 GiB download** with NVIDIA. Some tools are shared. The first run needs more disk space than the final media. Movie and sound restoration can take days on CPU. Sound restoration can require several GiB of available memory. On NVIDIA, use a CUDA-capable driver compatible with the bundled PyTorch build. No GPU is needed for the ordinary game.

Use **Stop after this step** for a clean interruption. The game stays playable when you stop. Choose the same settings and start the recipe again to reuse checked files. Each finished pack becomes available separately. A failed batch leaves its earlier work in `Workshop`. Keep it for resumption.

Switch back and forth with **Original** and **HD**. If you built graphics or movies along with sound, uncheck **Use restored sound** to hear the original mix with the new picture. A sound-only install keeps the original picture. Missing matches fall back to the game. Models can generate detail that was never recorded. Outputs can differ between processors, while the checks on inputs, timing, dimensions and sample counts stay the same.

## Updates, saves and recovery

The default library is **OpenNeverhood Data** beside the launcher. **Help & saves** opens that folder.

**Updating from Preview 1** rebuilds the player. The [movie timing fix](testing.md#movie-timing) is in the source tree. The download above still contains the earlier player. You can keep your existing movies, artwork and sound. Back up the **Saves** folder, close the game and launcher, then extract a newer kit built from this source into a separate folder. Open PowerShell in the new folder and run the following command with the full path to your existing library.

```powershell
.\OpenNeverhood.exe --library "D:\Games\My old kit\OpenNeverhood Data"
```

On **Rebuild your player**, leave the source blank and choose **Set up and play**. The launcher reuses the originals and switches players after the opening test passes. Use this command again or keep the `--library` argument in a shortcut to continue using that library. Starting the new launcher without it selects the default library beside the new kit.

* **Saves** holds your progress. Back it up before an update. The game and setup share a lock so two instances cannot change the same library at once.
* **Verify files** checks the active program, support libraries, the eight originals and installed HD packs. Reading all the movies can take several minutes. The active player checks its own files and originals again before launching.
* **Rebuild** can reuse the installed files. Leave the source blank to do so. Each successful rebuild creates a new directory in `copies`. The older copy remains until you remove it. `active.json` identifies the current one.
* For an update, extract the new kit separately and point it at the existing library. Keep the old kit and backups until the new version works.
* If an old or damaged HD set stops a build, close the launcher, move the **entire HD folder** to a backup outside the library and reopen the launcher. If needed, do the same with **Workshop** for a clean start. Keep **Saves** and **copies** in place.
* FlashSR can log `import error: torch` when its optional `torchaudio` import is unavailable. A subsequent `Ready` line with a PyTorch version means the required import succeeded. The restoration path uses SoundFile and FFmpeg and needs neither `torchaudio` nor `pydub`.
* `setup.log` records the last build, verification or launch. `last-game.log` records the player's messages. Review paths before sharing any excerpt. Keep your originals, local player, saves and media private.

## Building the ZIP

The package builder is separate from the [developer game build](build.md). Use 64-bit Windows, Python 3.11 or newer, CMake 3.20 or newer, Ninja, and the C# compiler that comes with .NET Framework 4.8. Choose an empty external workspace with a short path. From the OpenNeverhood source root, run

```powershell
py -3.13 -I -B setup\prepare_kit.py D:\Build\ONH --download
```

The [build lock](../setup/kit-lock.json) lists every external source file, toolchain archive, wheel and notice with a SHA-256 digest. The command fetches public build inputs, prepares the SDK, builds only the native host and utilities with one worker and assembles `D:\Build\ONH\OpenNeverhood-win64.zip`. It never asks for a game. No restoration weights are needed to make a kit. If CMake or Ninja is outside PATH, pass `--cmake` and `--ninja` with their absolute filenames.

For an offline build, omit `--download`. Provide local source directories with `--pcrecomp`, `--lab`, `--blast` and `--decoder`, plus one or more directories of named archives and notices after `--inputs`. Use exact upstream bytes, preserving line endings. An interrupted fetch can reuse the verified `cache` directory. Start a new workspace for each new build.

The CMake option `ONH_KIT_ONLY` excludes all translated objects and the game executable. The assembler checks the native archive member lists, enumerates every shipped file and validates the finished ZIP. An end user supplies the private part on first run. For game-free checks, run `py -3.13 -I -B tests\setup_test.py` from the checkout.

The setup flow takes inspiration from [OpenMKSF](https://github.com/CodaLilitari/OpenMKSF/blob/main/docs/windows-launcher.md). See the [launcher illustration notes](../setup/ARTWORK.md) for the artwork and the [testing notes](testing.md) for the extent of the runtime checks.
