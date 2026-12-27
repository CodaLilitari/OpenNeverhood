"""Exercise the optional test player without accessing a real user profile."""
import argparse
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from playtest import Player, batch, replay_events, scratch


def require(value, message):
    if not value:
        raise AssertionError(message)


def rejected(function, *args):
    try:
        function(*args)
    except ValueError:
        return
    raise AssertionError(f"Unexpectedly accepted {args!r}")


def enter_opening(p):
    # Dismiss the logos. Land inside the 15 fps opening with sound.
    for step in (15, 55, 95, 142):
        p.run([("step", step - p.frame), ("down", 32, 57), ("step", 3), ("up", 32, 57)])
    p.run([("step", 220 - p.frame)])
    require(p.count == 973 and 20 <= p.index < 60 and p.nonzero, "missing opening movie")


def device_recovery(player, game, tmp, pause):
    """A temporary loss of audio callbacks must not freeze a later frame."""
    with Player(player, game, tmp) as p:
        enter_opening(p)
        first, start, mixed = p.index, p.ms, p.mixed
        p.send(f"suspend {pause}")
        last = start
        gaps = []
        for _ in range(60):
            p.run([("step", 1)])
            require(p.count == 973, "left the opening during audio recovery")
            if p.index == first + len(gaps):
                continue
            require(p.index == first + len(gaps) + 1, "lost picture during audio recovery")
            gaps.append(p.ms - last)
            last = p.ms
            if len(gaps) == 48:
                break
        require(len(gaps) == 48, "movie stopped during audio recovery")
        if pause == 5000:
            require(p.mixed == mixed and 3150 <= last - start <= 3250,
                    "movie waited for an unavailable mixer")
            return
        require(max(gaps) <= 115, f"movie froze when audio resumed: {max(gaps)} ms")
        # At 15 fps we should have used about 3.2 seconds of PCM. The
        # interruption must not leave the sound permanently behind either.
        require(abs((p.mixed - mixed) / 44100 - 3.2) < 0.13, "sound did not catch up")


def movie_stall(player, game, tmp, pause):
    """A late frame must not let the next frames overwrite one another."""
    with Player(player, game, tmp) as p:
        enter_opening(p)
        first, start, mixed = p.index, p.ms, p.mixed
        indices = [first]
        if pause:
            p.send(f"stall {pause}")
        for _ in range(60):
            p.run([("step", 1)])
            require(p.count == 973, "left the opening early")
            if indices[-1] != p.index:
                indices.append(p.index)
            if p.index >= first + 48:
                break
        require(indices == list(range(first, first + 49)),
                f"{pause} ms pause lost opening frames {indices}")
        elapsed = p.ms - start
        # 48 frames take 3.2 seconds. The opening buffers about one
        # second of PCM. Silence after that cannot advance the picture.
        require(abs((p.mixed - mixed) * 1000 - elapsed * 44100) < 1100 * 1000,
                "the test mixer did not advance with the clock")
        if pause <= 320:
            require(3150 <= elapsed <= 3250, f"unexpected drift after {pause} ms: {elapsed}")
        else:
            require(4400 <= elapsed <= 4850, f"picture raced during silence: {elapsed}")
        if not pause:
            # The opening polls its final deadline twice. On the test clock
            # the game cuts from picture 971 directly to the next scene.
            # Waiting a second time adds a presentation at the boundary.
            last = p.count - 2
            p.run([("step", last - p.index)])
            require(p.count == 973 and p.index == last, "opening lost its last scheduled picture")
            p.run([("step", 1)])
            require(p.count == 0, "repeat wait inserted a picture at the cut")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path)
    parser.add_argument("game", type=Path)
    parser.add_argument("work", type=Path)
    args = parser.parse_args()
    player, game = args.player.resolve(), args.game.resolve()
    tmp = scratch(args.work, game)
    for commands in ([], "step 1", ["step -1"], ["step 20000", "step 1"],
                     ["grab"] * 7, ["click 640 0"], ["press 1 480"],
                     ["step 1", "move -1 8"], ["key invalid"], ["step 0"] * 257):
        rejected(batch, commands)
    fake = tmp / "media"
    fake.mkdir()
    rejected(scratch, fake / "inside", fake)
    (fake / ".git").mkdir()
    rejected(scratch, fake / "inside", game)
    trace = tmp / "boundary.txt"
    trace.write_text("1 move 12 12\n4 press 10 11\n4 release 10 11\n", encoding="ascii")
    first = replay_events(trace, 4)
    tail = replay_events(trace, 7, 4)
    require(first == [("move", 12, 12), ("step", 3)], "end boundary")
    require(first + tail == replay_events(trace, 7), "lost event at boundary")
    trace.write_text("3 move 1 2\n2 move 1 1\n", encoding="ascii")
    rejected(replay_events, trace, 5)

    with Player(player, game, tmp) as current:
        def denied(user, code, text):
            test = subprocess.run([player, game, user], cwd=tmp, env=current.env, timeout=30,
                                  stdin=subprocess.DEVNULL, capture_output=True)
            require(test.returncode == code and text in test.stderr,
                    (test.returncode, test.stderr[-500:]))

        denied(current.user, 1, b"User folder is in use")
        denied(fake / "inside", 1, b"Choose a user folder")
        other = tmp / "broken"
        other.mkdir()
        malformed = other / "saves.ini"
        data = b"HKCU\\Example\\bad=hex:0f7\n"
        malformed.write_bytes(data)
        denied(other, 65, b"Could not read all")
        require(malformed.read_bytes() == data, "bad save changed")
        require(current.frame == 1, "first player moved while blocked")
        status, _ = current.run(first + tail)
        require(status["frame"] == 7, "first player stopped")
    require(current.proc.returncode == 0, "test player failed on shutdown")
    # A stale lock file is harmless after a clean exit. Prove that a
    # second process can actually read this directory again.
    current.profile.write_bytes(data)
    denied(current.user, 65, b"Could not read all")
    require(current.profile.read_bytes() == data, "save changed after exit")
    # A user can install Sound without either visual pack. Such a directory
    # must not enable the HD compositor or count a missing optional movie.
    empty = tmp / "no-graphics"
    empty.mkdir()
    with Player(player, game, tmp, hd=empty) as audio_only:
        status, _ = audio_only.run(batch(["step 12"]))
        video = status["video"]
        require(not video["errors"] and not video["presented"], "unexpected visual pack")
    require(audio_only.proc.returncode == 0, "original picture path failed")
    # A damaged optional pack must report the failure and continue with
    # the game's own pixels. Do not write anything into the pack.
    pack = tmp / "damaged-pack"
    graphics = pack / "graphics"
    graphics.mkdir(parents=True)
    index = graphics / "placements.bin"
    index.write_bytes(b"bad index")
    (graphics / "raster.bin").touch()
    with Player(player, game, tmp, hd=pack) as fallback:
        status, _ = fallback.run(batch(["step 12"]))
        video = status["video"]
        require(video["presented"] == 13 and video["errors"] >= 1, "missing diagnostic")
        require(video["kind"] == "source" and not video["placements"], "bad pack was used")
    require(fallback.proc.returncode == 0 and index.read_bytes() == b"bad index",
            "failed to keep the original presentation")
    for pause in (0, 320, 2500):
        movie_stall(player, game, tmp, pause)
    for pause in (650, 5000):
        device_recovery(player, game, tmp, pause)
    print("PASS input validation, replay boundaries, profile lock, save and HD fallback, movie pacing")


if __name__ == "__main__":
    main()
