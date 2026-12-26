# Player validation

Use the [build instructions](build.md) to obtain a trusted compiled player and the [local tools](restoration.md) to prepare artwork. Keep the resulting media, captures, input logs, generated translation and game builds private.

## What has been exercised

* Native C code and the PCRecomp dispatch agreed with the x86 oracle on 6,581 lookups and 1,000 integer clock round trips. Archive and timing tests passed on Windows x64 and Linux x64.
* On Windows, the player started at the opening sequence, accepted Space and mouse input, drew the first room and the character walking to the lever, and advanced through the doorway to the room with five rings. The game host bound all 129 imports.
* A test-only slot was saved in original mode. A new Windows process loaded it with HD enabled. The same Windows save also loaded on Linux. Both checks saw the second room's background. This covers one early slot. Use a separate user-data folder and keep backups of saves you care about.
* Windows SDL's software renderer was also exercised with its dummy video driver and without headless mode. Mixer counts establish that nonzero audio samples reached the output stage. Physical display, audio hardware and input devices need separate testing.

## Reproduce the save and reload

`tests/roundtrip.py` accepts the game build, lab checkout, retail data, HD directory and a **new** external output directory. No other saves are loaded. The script creates a temporary player profile within that directory, runs three separate game processes and keeps the evidence.

```sh
python "$src/tests/roundtrip.py" native/OpenNeverhood "$lab" retail HD check-run
```

Use `play\OpenNeverhood.exe` for the player argument when running under Windows. The Python driver expects 575 presentations in the first room, 1,775 to enter the next room and save, and 844 to restart and reload. Only the first and last runs use HD. It checks both sets of image dimensions, distinct RGB colours, the active backgrounds, successful movie replacements, nonzero audio samples and save-file integrity. See `results.json` on success. Presentation counts are separate from game ticks. Replay timing can vary on a busy machine. Inspect the final capture and input log when a check fails.

## Placement tests

When building the player with tests enabled, `onh_compositor` calls the same presentation callbacks as the game. The Python driver writes a tiny generated pack in a fresh temporary directory, then removes the fixture when the test ends. It tests an asymmetric three-pixel-wide sprite over a 16 × 16 background. Horizontal placement, vertical placement, subpixel mirroring, right clipping, partial occlusion, a palette change and colour recovery are checked against exact pixel values. No game image is loaded by this test.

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

The original program can send `Undefined error!!` to the debugger even while images are displayed. In a 264-presentation diagnostic run, all 210 such reports were positive reference counts of one following a surface `Release`. The call sites were `0x4306E7` (95), `0x4307DC` (95) and `0x450538` (20). This explains those observed messages only. Other codes or call sites should be investigated separately.

The native counters show calls into the new C routines. With HD enabled, `ONH_TRACE=1` reports frame numbers, movie IDs and texture matches. The reported number of placements includes every presentation. Original mode has no HD presentation counts. Keep logs local because they can contain absolute paths.
