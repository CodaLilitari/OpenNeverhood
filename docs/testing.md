# Player validation

Use the [build instructions](build.md) to obtain a trusted compiled player and the [local tools](restoration.md) to prepare artwork. Keep the resulting media, captures, input logs, generated translation and game builds private.

## What has been exercised

* Native C code and the PCRecomp dispatch agreed with the x86 oracle on 6,581 lookups and 1,000 integer clock round trips. Archive and timing tests passed on Windows x64 and Linux x64.
* On Windows, the player started at the opening sequence, accepted Space and mouse input, drew the first room and the character walking to the lever, and advanced through the doorway to the room with five rings. The game host bound all 129 imports.
* A test-only slot was saved in original mode. A new Windows process loaded it with HD enabled. The same Windows save also loaded on Linux. Both checks saw the second room's background. That three-process test exercises one early slot. Use a separate user-data folder and keep backups of saves you care about.
* Windows SDL's software renderer was also exercised with its dummy video driver and without headless mode. Mixer counts establish that nonzero audio samples reached the output stage. Physical display, audio hardware and input devices need separate testing.

## Campaign route

The local Windows x64 playtest ran the game from a new user folder through both endings. The test used the supported US disc, [the optional session player](playtesting.md) and ordinary mouse and keyboard input. Its first launch had no saved data. Each subsequent process received only a copy of the slot file written by the preceding game, with two branches from the seventh process. Reaching a later checkpoint required using the Load Game menu. The run made no direct changes to puzzle state or saved values.

The route contains 5,492 input events, 251,358 presentations and 150 source-image checkpoints across nine launches. A presentation is a handoff to the display. It need not represent a new animation frame. The checks compare exact 640 × 480 RGB bytes from the original surface. They also compare save length, active movie offset and decoder position. The game clock and mixer run synchronously in this test. Audio checks measure the presence of nonzero samples and cannot establish the quality of a soundtrack or its synchronization at the speakers.

| Launch | What the input reached | Checks | Save slots at exit |
| --- | --- | ---: | ---: |
| 1 | Opening rooms, first exterior and platform sequence | 10 | 2 |
| 2 | Return trips between buildings and switches | 10 | 5 |
| 3 | Stairway, car and radio | 13 | 7 |
| 4 | Radio tuning, size changes and symbols | 22 | 12 |
| 5 | Memory puzzle, maze and balcony | 25 | 16 |
| 6 | Cannon controls and long movies | 26 | 18 |
| 7 | Palace, 20 discs and the three keys | 22 | 20 |
| 8 | First choice, credits and Options | 12 | 20 |
| 9 | Other choice, credits, Options and another reload | 10 | 20 |

The same 113,968-byte profile fed both choices. The two branches matched up to the decision, played distinct movies and reached Options again. The first seven launches and both branches cover one route through the puzzles. They do not exercise every state. The input traces, saves, game data and images stay outside this repository. The [campaign runner](playtesting.md#replay-a-route-across-processes) accepts a private route recorded with the same tools.

The [Walkthrough King](https://www.walkthroughking.com/text/neverhood.aspx) and [GameBoomers](https://gameboomers.com/wtcheats/pcNn/neverhood_walkthrough.htm) guides helped plan the route. All results above come from local play and replay.

## What the longer run exercised

* A scene script invoked a platform callback absent from the lab's dispatch table. The port supplies it at `0x00442460` in a private 10,332-entry table. The original lab has 10,331 entries. The player finishes any pending change of posture before attaching the character to the moving platform.
* Two short resource and streaming workers run synchronously through their original completion callbacks. This avoids leaving a detached host thread using guest state after its owner can be destroyed. Other kinds of jobs retain the existing implementation.
* A late save slot can span several kilobytes. The reader accepts complete records from files of up to 64 MiB and restores the newest-first menu order. The writer flushes a new sibling file before replacing the old one. See [save handling](build.md#saves). The synthetic test also checks a 65,537-byte binary value, a failed write and invalid hexadecimal data.
* Repeated radio seeks reuse the indexed picture and palette immediately before the desired frame. The game decoder still handles the requested frame and its audio. In one accelerated Windows test the same 1,206 presentations took 27.7 seconds before this change and 2.6 seconds afterward. Nine sampled source images agreed. Times depend on the machine and its load.

## Reproduce the save and reload

`tests/roundtrip.py` accepts the game build, lab checkout, retail data, HD directory and a **new** external output directory. No other saves are loaded. The script creates a temporary player profile within that directory, runs three separate game processes and keeps the evidence.

```sh
python "$src/tests/roundtrip.py" native/OpenNeverhood "$lab" retail HD check-run
```

Use `play\OpenNeverhood.exe` for the player argument when running under Windows. The Python driver expects 575 presentations in the first room, 1,775 to enter the next room and save, and 844 to restart and reload. Only the first and last runs use HD. It checks both sets of image dimensions, distinct RGB colours, the active backgrounds, successful movie replacements, nonzero audio samples and save-file integrity. See `results.json` on success. Presentation counts are separate from game ticks. Replay timing can vary on a busy machine. Inspect the final capture and input log when a check fails.

## Placement tests

When building the player with tests enabled, `onh_compositor` calls the same presentation callbacks as the game. The Python driver writes a tiny generated pack in a fresh temporary directory, then removes the fixture when the test ends. It tests an asymmetric three-pixel-wide sprite over a 16 × 16 background. It checks horizontal and vertical placement, subpixel mirroring, clipping, partial occlusion, palette changes and recovery against exact pixel values. It also checks a pose that shares background pixels with an empty wall, repeated frames, a marker spanning two cached bands, masked colour keys and a failed movie packet. No game image is loaded by this test.

On Linux the test runs under CTest when Python is available. For a cross-built Windows player, put the SDL runtime DLL directory on PATH and run the following in the external workspace.

```bat
python -B OpenNeverhood\tests\compositor.py win\onh_compositor.exe win
```

## Media checks

The Python scripts' `--check` mode verifies each source and output digest. The image check also validates alpha and adjacent palette references. To check the files using the player's own decoders, configure with testing enabled and build `onh_verify_hd`.

```sh
cmake --build native --target onh_verify_hd --parallel 1
native/onh_verify_hd retail HD
native/onh_verify_hd retail HD --all
```

The quick run reads every AVI packet table and decodes first, middle and last frames, including both sides of each OpenDML continuation. The exhaustive option decodes every video packet. Both modes exercise cropped and inset positions for each source size using synthetic indices, then read the original indices and opacity under each placement marker, decode all indexed and room-specific PNGs and check the size of each indexed live-palette texture. These are codec and layout tests. They do not establish that every scene plays or that every sprite is matched in game.

### Local US pack results

| Check | Observation |
| --- | --- |
| Movie decode on Windows | All 55,273 frames of the 551 AVIs through the shared SDL_image decoder |
| Large AVI | The first continuation in `1088081D` starts at zero-based frame 3,154 of 3,350. Both adjacent packets decoded. |
| Placement index | 83,166 horizontal and 1,285 vertical markers compared to the source indices and coverage |
| Player textures | 6,840 indexed PNGs decoded, 1,056 indexed live textures checked for expected length |
| Optional variants | 20 PNGs decoded and observed in the room, options and load traces |
| Offline graphics | 7,111 fixed-colour and 1,081 live-palette files passed output digest, mask and sampling checks |

The player can use only the subset with placement markers. Model coverage, file validity and actual presentation are separate measurements. Optional colour variants supplement the 8,192 files.

## Interpreting diagnostics

The original program can send `Undefined error!!` to the debugger even while images are displayed. In a 264-presentation diagnostic run, all 210 such reports were positive reference counts of one following a surface `Release`. The call sites were `0x4306E7` (95), `0x4307DC` (95) and `0x450538` (20). The player now counts positive reference results of exactly one at these sites and two further confirmed surface releases at `0x450DA5` and `0x450DE9`. Set `ONH_RAW_DIAGNOSTICS=1` to print them individually. Other codes and call sites still go to the original reporter.

The native counters show calls into the new C routines. With HD enabled, `ONH_TRACE=1` reports frame numbers, movie IDs and texture matches. The number of placements includes repeated displays of a matched layer. An inset video can have a separate HD console around it. Such frames count once under `movies` and are also tracked by the `composites` subtotal. `scenes` covers presentations with artwork and no matched movie. `reused` counts scene images reused with identical indices and palette. Original mode has no HD presentation counts. Keep logs local because they can contain absolute paths.
