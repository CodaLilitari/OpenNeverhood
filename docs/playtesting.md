# Local playtesting

The optional `onh_session` executable lets a test driver play a copy of the game, stop at a chosen presentation, send ordinary mouse and keyboard events, and inspect the result. It runs the same gameplay and presenter as the player. Its synthetic clock and synchronous mixer make long tests practical. Use [the regular player](testing.md) to test actual timing.

## Build outside the source tree

Configure the [player](build.md) with `BUILD_TESTING=ON` on Linux or MinGW-w64. The regular build skips this extra executable. Build it explicitly. The examples use the directory names from the build guide, Python 3.11 or newer, and an external working directory.

```sh
cmake --build native --target onh_session --parallel 1
python3 -m venv test-env
test-env/bin/python -m pip install -r "$src/tools/requirements-mcp.txt"
test-env/bin/python -B "$src/tests/sessions.py" native/onh_session retail runs
test-env/bin/python -B "$src/tests/mcp_smoke.py" native/onh_session "$lab" retail HD runs
```

On Windows build `onh_session` in the `win` configuration. Use `test-env\Scripts\python.exe` and `win\onh_session.exe` in the commands. Keep the same four runtime DLLs as the normal player beside the test executable or on its private PATH. A typical setup in a command prompt is

```bat
set "PATH=%CD%\play;%PATH%"
test-env\Scripts\python.exe -B OpenNeverhood\tests\sessions.py win\onh_session.exe retail runs
```

The first test checks input validation, trace boundaries, two processes competing for one disposable profile, a damaged save file and fallback with a broken HD index. The second uses a real stdio client to open the game, save in the next room, and access the slot in two new processes. It checks the returned images, the active scene and that the HD frame differs from nearest-neighbour enlargement. It requires the HD pack. Only the MCP server and its client test need the [Python MCP SDK](https://github.com/modelcontextprotocol/python-sdk). The capture and replay client uses Pillow.

## Start the optional MCP server

Set your MCP client to launch the Python interpreter in that environment with the following arguments. Use absolute paths when the client has a different working directory.

```sh
test-env/bin/python -B "$src/tools/onh_mcp.py" \
  --player "$PWD/native/onh_session" --game "$PWD/retail" \
  --work "$PWD/runs" --hd "$PWD/HD" --replay "$lab/tests/door.txt"
```

Build the test executable from the same checkout as the Python client. No network listener or background service is required. The client starts one server on demand. `--hd`, `--replay` and `--seed` are optional. The last option takes a local `saves.ini`, which the server copies. Only select trusted game data, profiles, executables and input logs. Keep test output separate from Git, the game, the HD pack and your regular saves. The client can receive captures of the game and metadata. Choose a local client if those must stay on this machine.

| Tool | Example arguments | Effect |
| --- | --- | --- |
| `game_begin` | `{"replay_to":1490}` | Launch a fresh process. With the example trace, skip the opening and walk through the first door. Omit the trace and arguments to start at the first presentation. |
| `game_act` | `{"actions":["move 310 240 5","click 90 320 80","levels","original","grab"]}` | Deliver one batch, measure the mixer and return source and presented PNGs. |
| `game_state` | `{}` | Read the presentation number, synthetic time, movie position, sample counts, save size, HD usage and exit status without stepping. |
| `game_bookmark` | `{}` | Copy the current saved slots. Use the in-game Save menu first. |
| `game_stop` | `{}` | Close the test player. Keep the run on disk. |

The top-level `clip` value is a bank offset. `movie_frame` is the decoder position. In the nested `video` report, `kind` identifies an original view (`source`), a matched scene or a matched movie. `resource` names the backdrop or clip if known. `video.movie_frame` gives the frame that actually matched the screen. A decoder may run ahead of the screen. Each capture has its own `video` report, even if the batch continues past that frame.

The `video` counters cover the current player process. `presented` counts HD compositions, `movies` and `scenes` count mutually exclusive presentations, and `placements` counts individual artwork matches. `composites` counts movie presentations with a separately matched scene behind the movie. `reused` counts unchanged scenes reused by the renderer. These last two can overlap. Use `errors` to check for failed replacements. A match count alone cannot establish visual quality.

After stopping, pass the returned bookmark string to `game_begin` on that server, optionally with `"hd":true`. Use Options to load a slot. A bookmark preserves the game's own saved state. It cannot freeze an animation or recover progress between saves. After disconnecting, the next server can start with `--seed /path/to/save-N.ini`. The server accepts no arbitrary paths from tool calls.

Actions use 640 × 480 coordinates in both modes. Each wait counts presentations. Movie and scene clocks differ.

The state includes `guest_handles` with opened, closed, live, peak and failed counts. The `sound` object reports the pack inventory and the number of distinct effect, music and film records selected. Its `buffer` and `stream` groups cover DirectSound and Smacker respectively. Compare `supplied` with `matched` for original frames, and `active` with `missed` for nonzero samples. `bad` counts block verification failures. `mixed` and `changed` count mixer lookups and output differences before volume and pan. These counters can show which path ran. Use `levels` to check the resulting stereo mix. The optional pack can be absent, in which case the replacement counters are zero.

* `step N` advances without input. `move X Y`, `press X Y` and `release X Y` accept an optional wait.
* `click X Y [wait [hold [pre]]]` moves to the target, waits five presentations, presses for four, releases and waits 60 by default. Use the individual actions for drags.
* `key NAME [wait]` holds for three presentations and waits 40 after release by default. Use a letter, digit, `space`, `esc`, `enter` or `backspace`.
* `levels` reports stereo sample-frame counts, nonzero sample frames, peak and RMS since the last reading. Samples are discarded.
* `original` grabs the original 640 × 480 RGB view. `grab` returns the presented image. A working HD canvas is 1280 × 960. Its size alone cannot prove a given sprite or movie was enhanced.

The server validates a complete batch before it sends input. One batch allows 256 actions, 20,000 presentations and six images. The default deadline is 90 seconds per batch. Set `--timeout` up to 3600 on a slower machine. A timeout stops only that test player. After a runtime failure inspect `game.log` and start a fresh session.

## Replay a route across processes

Each session has a new directory containing `input.txt`, `game.log`, `results.jsonl`, captures and a private `user` folder. The trace consists of frame, action and two integers. A capture at presentation N is taken before the events stamped N. The numbers in each `rgb_sha256` field identify the raw RGB bytes in row order, without a PNG header. For each milestone use the hash returned by `original`, even if playing in HD.

Keep copies of the input logs and a JSON manifest together in a private directory. The following example uses placeholder hashes. Replace each with the 64 lowercase hex digits recorded at the indicated presentation.

```json
{
  "chapters": [
    {"name":"first", "input":"first.txt", "audio":true,
     "checks":[{"frame":1775, "rgb_sha256":"REPLACE_WITH_FIRST_SOURCE_HASH"}]},
    {"name":"resume", "from":"first", "input":"resume.txt",
     "checks":[{"frame":804, "rgb_sha256":"REPLACE_WITH_RESUME_SOURCE_HASH"}]}
  ]
}
```

```sh
test-env/bin/python -B "$src/tests/campaign.py" native/onh_session retail runs route/checks.json
test-env/bin/python -B "$src/tests/campaign.py" native/onh_session retail runs route/checks.json --hd HD
```

Each chapter starts a new process. A chapter without `from` starts empty. A child gets a copy of the parent's final saves and must select a slot via recorded inputs. Two children of the same parent can exercise different choices. Add checks for `clip`, `movie_frame`, `clock_ms` or `save_bytes` to narrow failures. Use `"audio":true` for chapters expected to emit sound. In HD you can also require an exact `hd_sha256` or selected presentation fields such as `"video":{"kind":"scene","resource":"I-12C23307"}`. HD hashes can differ across decoder versions. The driver checks shutdown, unresolved callbacks, save errors, image dimensions, source hashes and presenter errors. A failed check stops the run. The external `report.json` lists completed chapters. Each session's JSON lines and captures are available for inspection. Pass `--trace-hd` with `--hd` to log placements for the [room-colour tool](restoration.md), first sound matches and nonzero samples that fell back to original playback. Traces can be large. Omit that flag for normal use. To review an HD capture with a draggable divider, give its original-and-HD PNG pair to [the comparison tool](restoration.md#watch-and-compare-locally).

The clock controls the host timers and pumps the game's stereo mixer while the test is running. System time, compiler and platform differences can still affect a replay. Test original and HD against a known route on the same build first, then investigate differences on other targets. This does not exercise physical input devices, display drivers or speakers.
