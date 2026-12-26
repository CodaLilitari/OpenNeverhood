"""Exercise the first two rooms and a save/load round trip with a fresh user folder.

The game application runs headless in three separate processes. The only input
is the replay delivered by the compatibility host. Keep output private.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import time


def click(start, x, y):
    return "".join(f"{start+delta} {event} {x} {y}\n" for delta, event in
                   [(0, "move"), (6, "press"), (10, "release")])


def key(start, vk, scan):
    return f"{start} down {vk} {scan}\n{start+3} up {vk} {scan}\n"


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def check(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def check_capture(path, width, height):
    pixels = path.read_bytes()
    prefix = f"P6\n{width} {height}\n255\n".encode()
    check(pixels.startswith(prefix) and len(pixels) == len(prefix) + width*height*3,
          f"Unexpected capture {path.name}")
    rgb = memoryview(pixels)[len(prefix):]
    colors = set(zip(rgb[0::3], rgb[1::3], rgb[2::3]))
    check(len(colors) > 64, f"Empty capture {path.name}")


def run(args):
    out = args.output.resolve()
    if any((p / ".git").exists() for p in (out, *out.parents)):
        raise ValueError("Choose a private output directory outside Git")
    out.mkdir(parents=True, exist_ok=False)
    user = out / "user"
    user.mkdir()
    exe, retail, hd = (p.resolve(strict=True) for p in (args.exe, args.retail, args.hd))
    tests = args.lab.resolve(strict=True) / "tests"
    results = {"executable_sha256": digest(exe), "runs": {}}

    def session(name, count, script, enhanced, room=None):
        trace = out / (name + ".log")
        capture = out / (name + ".ppm")
        inputs = out / (name + ".txt")
        inputs.write_text(script, encoding="ascii", newline="\n")
        source = out / (name + "-source.ppm")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("NH_", "ONH_"))}
        env.update(NH_HEADLESS="1", NH_FRAMES=str(count), NH_INPUT=str(inputs),
                   NH_CAPTURE=str(capture), NH_AUDIO_STATS="1", SDL_VIDEODRIVER="dummy",
                   SDL_AUDIODRIVER="dummy", ONH_TRACE="1")
        if enhanced:
            env["NH_CAPTURE_SOURCE"] = str(source)
        then = time.monotonic()
        with trace.open("xb") as log:
            command = [exe, retail, user] + ([hd] if enhanced else [])
            subprocess.run(command, env=env, cwd=out, stdin=subprocess.DEVNULL, stdout=log,
                           stderr=subprocess.STDOUT, timeout=args.timeout, check=True)
        seconds = round(time.monotonic()-then, 2)
        text = trace.read_text(encoding="utf-8", errors="replace")
        check("bound 129 imports, 0 unresolved" in text, "Import check failed")
        check(f"stopped after {count} presented frames" in text, "Short run")
        meter = re.search(r"mixer stereo frames=(\d+) nonzero=(\d+)", text)
        check(meter and int(meter[2]) > 0, "No audio reached the test mixer")
        matched = re.search(r"presented=(\d+) movies=(\d+) scenes=(\d+) placements=(\d+) errors=(\d+)", text)
        check(matched and int(matched[5]) == 0, "Presenter reported an error")
        if enhanced:
            check(int(matched[1]) == count and int(matched[2]) and int(matched[3]),
                  "No evidence for both a restored movie and an HD scene")
            check(f"[hd] {count} {room} 0,0" in text, "Expected background was absent at capture")
            check_capture(capture, 1280, 960)
            check_capture(source, 640, 480)
        else:
            check_capture(capture, 640, 480)
        results["runs"][name] = dict(seconds=seconds, frames=count, nonzero=int(meter[2]),
                                      movie_frames=int(matched[2]), scenes=int(matched[3]),
                                      capture_sha256=digest(capture))
        print(name, results["runs"][name], flush=True)

    wake = (tests / "wake.txt").read_text(encoding="ascii")
    door = (tests / "door.txt").read_text(encoding="ascii")
    skip = "".join(row for row in wake.splitlines(True) if int(row.split()[0]) < 365)
    # Save in original mode, then restart with restored artwork and load the
    # newly created slot. Neither run sees the player's personal saves.
    save = door + key(1490, 27, 1) + click(1570, 90, 268)
    for n, (vk, scan) in enumerate([(81,16), (65,30), (84,20), (69,18), (83,31), (84,20)]):
        save += key(1640+6*n, vk, scan)
    save += click(1700, 563, 130)
    load = skip + key(380, 27, 1) + click(466, 80, 207)
    load += click(556, 292, 149) + click(609, 78, 132)
    session("wake", 575, wake, True, "I-4086520E")
    session("save", 1775, save, False)
    state = user / "saves.ini"
    check(state.exists() and b"qatest" in state.read_bytes().lower(), "Missing test save")
    results["save_sha256"] = digest(state)
    session("load", 844, load, True, "I-12C23307")
    check(digest(state) == results["save_sha256"], "Loading changed the save file")
    (out / "results.json").write_text(json.dumps(results, indent=2) + "\n", encoding="ascii")
    print("PASS first room, original-mode save, HD second-room reload")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ["exe", "lab", "retail", "hd", "output"]:
        p.add_argument(name, type=Path)
    p.add_argument("--timeout", type=int, default=360, help="Seconds allowed per process")
    run(p.parse_args())
