# Player validation

Use the [build instructions](build.md) to obtain a trusted compiled player and the [local tools](restoration.md) to prepare artwork. Keep the resulting media, captures, input logs, generated translation and game builds private.

## What has been exercised

* Native C code and the PCRecomp dispatch agreed with the x86 oracle on 6,581 lookups and 1,000 integer clock round trips. Archive and timing tests passed on Windows x64 and Linux x64.
* On Windows, the player started at the opening sequence, accepted Space and mouse input, drew the first room and the character walking to the lever, and advanced through the doorway to the room with five rings. The game host bound all 129 imports.
* A test-only slot was saved in original mode. A new Windows process loaded it with HD enabled. The same Windows save also loaded on Linux. Both checks saw the second room's background. That three-process test exercises one early slot. Use a separate user-data folder and keep backups of saves you care about.
* Windows SDL's software renderer was also exercised with its dummy video driver and without headless mode. Mixer counts establish that nonzero audio samples reached the output stage. Physical display, audio hardware and input devices need separate testing.

## Windows setup

Run `python -I -B tests/setup_test.py` with Python 3.11 or newer. The tests use a synthetic disc directory, test stubs in place of the translator and player, and a simulated resumed download. They check edition and kit mismatches, safe replacement, cancellation, mixed HD selections, receipt verification and preservation of previous copies and saves. No game files or network access are needed. The Windows-only [UI probe](../tests/LauncherProbe.cs) draws the launcher offscreen and checks its controls at several sizes.

For an owner test, [make the Windows kit](windows.md#building-the-zip), unpack it into a fresh folder outside Git, and supply the supported disc. Setup verifies the original files against [the US edition](../setup/disc-us.json), translates 10,331 functions and links the result locally. It checks the 57th presentation against a known SHA-256 before switching the active player. Rebuild with a wrong input and confirm that the earlier copy remains playable.

The [owner installation test](../tests/LauncherInstall.cs) drives the actual packaged form invisibly. Compile it in a disposable extraction. It refuses a directory containing an existing library. The form uses its preview setting for a bounded second boot in place of the interactive session. It exercises selection of a single pack without downloading it, and tries to rebuild from a deliberately wrong directory. The active copy must be unchanged and able to start again.

```powershell
$folder = 'D:\Test\Clay & Copper Ω\OpenNeverhood'
$csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
& $csc /nologo /platform:x64 /codepage:65001 /r:System.Windows.Forms.dll "/out:$folder\Probe.exe" tests\LauncherInstall.cs
& "$folder\Probe.exe" "D:\Media\Neverhood.cue"
```

### Windows kit results

A fresh extraction in a path containing spaces, an ampersand and a Greek letter passed the owner installation test. The packaged launcher imported the original disc ZIP offline, built the local player, verified it, rejected a folder missing the executable and started the previous copy again. Its test profile left the normal save folder untouched.

The player it built reached the first room, saved in Original and reloaded in HD in three processes with the ordinary clock and dummy SDL devices. Loading kept the save byte-for-byte intact. At presentation 575, a sound-only test using four restored tracks kept the full 640 × 480 image identical to Original. The artwork-only test rendered a 1280 × 960 room without using HD movies. The movie-only test used the HD opening clip without drawing any HD room layers.

After all three packs were installed, **Verify files** checked the original files, player and all three pack fingerprints. The installed player also started with restored movies and sound after the temporary GPU environment and sound model cache were removed.

The full local packs were built in stages. Portable tests included a fresh export of the artwork and sound inventories, selected neural renders, a complete short movie with audio, and a four-track sound pack. These tests do not establish a fresh end-to-end render of all three packs from a single launcher invocation.

The output checks compare the sound and film timelines with the originals. Neural inference can vary by processor, driver and math library. Each installed pack records its own fingerprint after verification. **Verify files** checks against that build, so a working installation needs no model or network to recheck its files.

## Movie timing

The Preview 2 results below describe a local Windows candidate. The Preview 1 download predates these changes. The full campaign results in the next section are from the earlier reference run.

A late picture could make several others disappear. When the game tried to catch up, it could submit several pictures inside one 15 ms display interval. A long read could also empty the sound buffer while the movie clock kept advancing.

Both Original and HD need compressed frames from the original game archives. Preview 2 tries to read the whole run of frame data before the first timed decode. All open movies share a 32 MiB limit. If a movie starts partway through, the data does not fit or the bulk read fails, the decoder can still read individual packets. A slow drive can add a pause before playback begins.

In a Windows opening replay, the timing fix alone preserved all 973 pictures but the decoder made 977 archive reads after the first frame. One 3,220-byte read took 836 ms. With buffering, the player read 4,916,056 bytes in one call before starting the clock, then made zero archive reads between pictures. The longest interval between display calls fell from 854 to 85 ms in these two runs. System load and disk cache state varied. In a separate check across all 551 movies, the buffered data matched the original bytes for 55,273 frames read in both directions.

The HD player also prepares the movie index before starting playback. It reads the next group of compressed frames while the current group plays. For restored sound it asks the operating system to [read the selected track ahead](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-prefetchvirtualmemory) outside the mixer lock. Decoding and drawing stay on the presentation thread. No change to a movie or sound pack is required.

During catch-up the player checks for a 33 ms interval between display attempts on a 15 fps movie. This interval is measured from the start of a presentation. When sound is playing, the movie clock accounts for samples the mixer actually used. If the device stops responding, the picture can continue. When sound returns, its timing correction is limited to half a frame per picture. The player applies this limit once per new frame. Polling a final frame twice must not insert an extra picture at a cut. Seeks and loops keep the game's own timeline, including short animations that resume when you close a menu.

[Run the session tests](playtesting.md#build-outside-the-source-tree) with the original files and a disposable profile. The test clock advances on timer polls and explicit waits. Reading it for a playback measurement leaves it unchanged. The following checks cover 48 frames of the opening at 15 fps. The uninterrupted run continues to the cut into gameplay.

| Interruption | Preview 2 result |
| --- | --- |
| None | All 48 frames in 3.2 seconds |
| Foreground paused for 320 ms | All 48 in 3.2 seconds, including the pause. The earlier player jumped from frame 38 to 44. |
| Foreground paused for 2.5 seconds | All 48 in about 4.67 seconds. The earlier player advanced from 38 to 59 to 76. The extra time accounts for silence after the buffer emptied. |
| Audio callbacks suspended for 650 ms | All 48 frames with no gap over 115 ms |
| No callbacks during the interval | All 48 in 3.2 seconds |

A separate Windows replay checks the short ending. The game decodes 370 frames and requests pictures 0 through 368 before cutting away. An instrumented build counted the original decodes, HD pictures and SDL display calls separately. With an imposed 320 ms delay, all 369 requested pictures reached a hidden Direct3D 11 window in order. Repeated refreshes of the same picture did not count toward that total. With a 2.5 s stall in the same scene, Preview 1 cut away with 1.71 seconds of sound still queued. Preview 2 had 87 ms left. Both builds submitted all 369 pictures in that comparison. These tests check submissions to the renderer with simulated audio. Physical display timing and speaker output depend on the machine.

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

### HD replay

With all three packs enabled, the Windows session player matched all 150 original images and reached both endings. The presenter reported 79,855 movie presentations (including 10,465 with artwork over the movie), 170,325 artwork-only presentations and zero errors. The sound trace identified 230 effect or voice IDs, 32 music IDs and 68 film soundtracks. Neither the buffer nor the streaming mixer reported a missed match. The [separate pack checks](#owner-local-audio-checks) cover recordings the route did not use.

To test the cursor, two replays captured the same 150 checkpoints before and after enabling the HD pointer. For each capture, the test read the active 32 × 32 tile from the original sheet and mapped its opaque pixels to the HD image. The 100 pairs with visible changes differed only within that mask. The other 50 pairs were identical. This comparison uses the scene before the final resize.

### Continuous play

A second Windows route used one game process from a clean profile to both endings. It took 5,690 input events and 247,752 presentations. The game generated different tile, radio, symbol, card, tube and key puzzles. The solutions came from the screen and were entered with the mouse. After the first credits the route returned to Options and loaded the last save to try the other choice. The final profile had 20 slots and the same digest before and after both branches.

An input error in the private controller stopped the first attempt late in the game. A new process replayed the recorded input from the start, matched 12 intermediate images, clocks, movie positions, handle counts and save lengths, then continued. The completed process opened 1,056 guest handles with at most five live at a time. This measures allocations in the emulated handle table. It does not count all OS handles or prove that every lifetime is correct.

[Dan Kennedy’s walkthrough](https://www.justadventure.com/walkthrough/neverhood-walkthrough/) helped locate the key clue. Each route used the numbers on its own projected image.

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
| Optional variants | 238 PNGs checked across 54 room palettes. The nine-launch replay used 226 variants in 53 rooms. |
| Offline graphics | 7,111 fixed-colour and 1,081 live-palette files passed output digest, mask and sampling checks |

The player can use only the subset with placement markers. Model coverage, file validity and actual presentation are separate measurements. Optional colour variants supplement the 8,192 files.

## Sound and final scaling

With testing enabled, `onh_sound_test --fixture NEW_FILE.onh` checks a generated sound, a split ring write, short tails, movie identity, invalidation and damaged data. Supply a fresh private filename. Pass a complete [sound pack](sound.md) as the only argument to compare every output phase against the packed PCM. This exercises the matcher without starting the guest. The DSP unit tests use generated signals and require NumPy, SciPy and python-soxr. With SoundFile installed, the pipeline test builds a five-track fixture from noise and silence in an external working directory. It checks aliases, both source rates, quantized PCM, the listening page and rejection of swapped receipts or changed playback files. Neither test requires a model.

```sh
python -B OpenNeverhood/tests/test_sound_dsp.py -v
python -B OpenNeverhood/tests/sound_pipeline.py native/onh_sound_test audio-check
native/onh_sound_test HD/sound.onh
SDL_VIDEODRIVER=dummy native/onh_scaler
```

With a local 1280 × 960 PNG and a new external output directory as arguments, `onh_scaler` can also compare the toolkit's sharp and linear modes with the final filter at four sizes. The automatic scene captures are taken **before** that last scaling step. A check of the final SDL target is separate.

### Owner-local audio checks

* The source export yielded 432 IDs for 420 distinct recordings. All 432 passed readback of both the 48 kHz master and the 44.1 kHz game copy. The adaptive pass processed 430. Two very short inputs (22 and 133 frames) used resampling alone. The largest measured loudness changes were 0.351 LU for the master and 0.365 LU for the game copy, rounded up. All 442 protected gaps remained silent.
* The native matcher read back the complete pack without a sample mismatch, including wrapped writes. A separate check sent all 39,050 movie audio packets through the game's Smacker decoder. The 55,546,418 source frames agreed with the independently decoded PCM. All restored movie playback phases agreed with the pack.
* A temporary tap at the stereo mixer captured 4,040,704 frames of an early room sequence and 2,480,128 frames of the opening. Both used the test clock and the same inputs for each comparison. With HD graphics and original audio, both captures matched original mode byte for byte. In the room sequence, 404 channel samples reached full scale in original mode and none in restored mode. The restored room mix peaked at −0.30 dBFS on the sample grid and about −0.18 dB on a 4× oversampled grid. The measurements cover those two sequences only.
* A timed build saw a write hold the mixer for about 75 ms before the preparation step was moved outside the audio lock. With the revised code the longest measured publication was under 0.1 ms and the longest invalidation under 0.6 ms. Timing is machine-dependent. The tests did not measure physical playback latency.

### Final display readback

A test harness fed SDL events to the production rendering path on Windows with a dummy video device and software renderer. Mouse input mapped to game coordinates (150, 409) and (89, 320). At presentation 541 the final 4∶3 rectangles were 1440 × 1080 centered in 1920 × 1080 and 2880 × 2160 centered in 3840 × 2160. Both readbacks matched the filter test's RGB output for the respective incoming frames. The two real-time runs can show slightly different character poses. At the native 1280 × 960 size the bypass kept the incoming pixels unchanged. A hardware display, GPU driver and physical input devices remain separate checks.

## Interpreting diagnostics

The original program can send `Undefined error!!` to the debugger even while images are displayed. In a 264-presentation diagnostic run, all 210 such reports were positive reference counts of one following a surface `Release`. The call sites were `0x4306E7` (95), `0x4307DC` (95) and `0x450538` (20). The player now counts positive reference results of exactly one at these sites and two further confirmed surface releases at `0x450DA5` and `0x450DE9`. Set `ONH_RAW_DIAGNOSTICS=1` to print them individually. Other codes and call sites still go to the original reporter.

The native counters show calls into the new C routines. With HD enabled, `ONH_TRACE=1` reports frame numbers, movie IDs and texture matches. The number of placements includes repeated displays of a matched layer. An inset video can have a separate HD console around it. Such frames count once under `movies` and are also tracked by the `composites` subtotal. `scenes` covers presentations with artwork and no matched movie. `reused` counts scene images reused with identical indices and palette. Original mode has no HD presentation counts. Keep logs local because they can contain absolute paths.
