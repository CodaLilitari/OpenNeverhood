"""Check private input traces across fresh processes and branching save histories.

See docs/playtesting.md for the JSON format. No profile, game data or game logic
is supplied by a manifest. Each new process starts empty or on a copy of the
profile produced by an earlier chapter of this same run.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from playtest import Player, batch, replay_events, scratch


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def plan(path):
    base = path.resolve(strict=True).parent
    chapters = json.loads(path.read_text(encoding="utf-8"))["chapters"]
    if not chapters:
        raise ValueError("No chapters")
    names = set()
    for part in chapters:
        name = part["name"]
        if not re.fullmatch(r"[\w.-]{1,64}", name) or name in names:
            raise ValueError(f"Bad or duplicate chapter name {name}")
        if part.get("from") is not None and part["from"] not in names:
            raise ValueError(f"{name} needs a previous chapter")
        names.add(name)
        trace = (base / part["input"]).resolve(strict=True)
        if not trace.is_relative_to(base) or not trace.is_file():
            raise ValueError(f"{name} needs a local trace in the manifest directory")
        last = 0
        for check in part["checks"]:
            n = check["frame"]
            if type(n) is not int or not last < n <= 1_000_000:
                raise ValueError(f"{name} frame numbers must be positive and increase")
            for field in ("rgb_sha256", "hd_sha256"):
                if field == "hd_sha256" and field not in check:
                    continue
                if not re.fullmatch("[0-9a-f]{64}", check[field]):
                    raise ValueError(f"{name} needs a valid {field}")
            last = n
        if not last:
            raise ValueError(f"No checkpoints in {name}")
        part["input"] = trace
    return chapters


def expect(ok, message):
    if not ok:
        raise RuntimeError(message)


def run_part(args, root, part, seed):
    start = time.monotonic()
    name, trace = part["name"], part["input"]
    prior = digest(seed) if seed else None
    with Player(args.player, args.game, root, args.hd, seed, args.timeout,
                trace_hd=args.trace_hd) as game:
        print(name, game.root.name, flush=True)
        for expected in part["checks"]:
            frame = expected["frame"]
            label = f"{name} at {frame}"
            events = replay_events(trace, frame, game.frame)
            commands = batch(["levels", "original"] + (["grab"] if args.hd else []))
            data, _ = game.run(events + commands)
            source = data["captures"][0]
            actual = source["rgb_sha256"]
            expect((source["width"], source["height"]) == (640, 480), f"{label} source size")
            expect(actual == expected["rgb_sha256"], f"{label} source RGB changed to {actual}")
            if args.hd:
                rendered = data["captures"][1]
                expect((rendered["width"], rendered["height"]) == (1280, 960), f"{label} HD size")
                if "hd_sha256" in expected:
                    expect(rendered["rgb_sha256"] == expected["hd_sha256"], f"{label} HD pixels")
                for key in ("kind", "resource", "movie_frame"):
                    if key in expected.get("video", {}):
                        expect(data["video"][key] == expected["video"][key],
                               f"{label} presented {key} changed to {data['video'][key]}")
            for key in ("clip", "movie_frame", "clock_ms", "save_bytes"):
                if key in expected:
                    expect(data[key] == expected[key], f"{label} {key} changed to {data[key]}")
            print(f"  {label} {actual[:12]} {time.monotonic()-start:.1f}s", flush=True)
        if part.get("audio", False):
            expect(game.nonzero > 0, f"{name} silent mixer")
        saved = game.checkpoint() if game.profile.is_file() else None
    if seed:
        expect(digest(seed) == prior, f"{name} modified its parent's saved game")
    log = game.log.read_text(encoding="utf-8", errors="replace")
    expect(game.proc.returncode == 0, f"{name} exit {game.proc.returncode}")
    expect("ICALL: unresolved" not in log and "Save failed" not in log, f"{name} host error")
    stats = re.search(r"presented=(\d+) movies=(\d+) scenes=(\d+) placements=(\d+) errors=(\d+)", log)
    expect(stats is not None, f"{name} missing presentation counters")
    counters = dict(zip(("presented", "movies", "scenes", "placements", "errors"),
                        map(int, stats.groups())))
    expect(not counters["errors"], f"{name} presenter error")
    expect(all(data["video"][key] == value for key, value in counters.items()),
           f"{name} final frame disagrees with presentation log")
    counters["reused"] = data["video"]["reused"]
    counters["composites"] = data["video"]["composites"]
    counters["sound"] = data["sound"]
    for channel in ("stream", "buffer"):
        expect(not data["sound"][channel]["bad"], f"{name} corrupt sound block in {channel}")
    counters["guest_handles"] = data["guest_handles"]
    expect(not data["guest_handles"]["failed"], f"{name} guest handle allocation failed")
    if args.hd:
        expect(counters["presented"] == game.frame, f"{name} missed HD frames")
        expect(counters["scenes"] + counters["movies"] > 0, f"{name} no HD replacements")
    return saved, dict(name=name, session=game.root.name, parent=part.get("from"),
                       frames=game.frame, checks=len(part["checks"]), input_sha256=digest(trace),
                       events=len(game.input.read_text(encoding="ascii").splitlines()),
                       parent_save_sha256=prior, save_sha256=digest(saved) if saved else None,
                       mixed=game.mixed, nonzero=game.nonzero, elapsed=round(time.monotonic()-start, 2),
                       save_bytes=data["save_bytes"], **counters)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path)
    parser.add_argument("game", type=Path)
    parser.add_argument("work", type=Path)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--hd", type=Path)
    parser.add_argument("--trace-hd", action="store_true",
                        help="log placements, first sound matches and missing audio locally")
    parser.add_argument("--timeout", type=float, default=300, help="seconds per checkpoint")
    args = parser.parse_args()
    parts = plan(args.manifest)
    root = scratch(args.work, args.game, args.hd)
    print(root, flush=True)
    saves = {}
    results = dict(player_sha256=digest(args.player), manifest_sha256=digest(args.manifest),
                   hd=bool(args.hd), chapters=[])
    for part in parts:
        parent = part.get("from")
        seed = saves.get(parent)
        expect(parent is None or seed is not None, f"Missing save from {parent}")
        saved, report = run_part(args, root, part, seed)
        saves[part["name"]] = saved
        results["chapters"].append(report)
        (root / "report.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print("PASS", sum(r["checks"] for r in results["chapters"]), "checkpoints")


if __name__ == "__main__":
    main()
