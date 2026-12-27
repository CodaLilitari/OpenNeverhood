"""Local protocol client for onh_session. No access to the user's desktop.

A session owns a new directory, including its own save file. Only normal
mouse and keyboard events reach the game. Frame numbers count presents,
not a fixed number of milliseconds. Real-time tests use roundtrip.py.
"""
from __future__ import annotations

from contextlib import contextmanager, suppress
import hashlib
import io
import json
import math
import os
from pathlib import Path
import subprocess
import tempfile
import threading


# Windows virtual keys and set-1 scan codes, in keyboard order.
KEYS = dict(zip("1234567890", range(2, 12)))
KEYS.update(zip("QWERTYUIOP", range(16, 26)))
KEYS.update(zip("ASDFGHJKL", range(30, 39)))
KEYS.update(zip("ZXCVBNM", range(44, 51)))
SPECIAL = {"esc": (27, 1), "space": (32, 57), "enter": (13, 28), "backspace": (8, 14)}
MOUSE = ("move", "press", "release")
EVENTS = MOUSE + ("down", "up")


def validate_event(mode: str, a: int, b: int) -> None:
    if mode not in EVENTS:
        raise ValueError("Expected a mouse or key event")
    w, h = (640, 480) if mode in MOUSE else (256, 256)
    if not (0 <= a < w and 0 <= b < h):
        raise ValueError(f"{mode} outside the allowed range")


def parse(action: str) -> list[tuple]:
    """Validate the entire batch before sending events."""
    if not isinstance(action, str) or not 1 <= len(action) <= 80:
        raise ValueError("Expected one short action per line")
    words = action.lower().split()
    if not words:
        raise ValueError("Empty action")
    mode, args = words[0], words[1:]
    if mode == "key" and len(args) in (1, 2):
        key = args[0]
        if key in SPECIAL:
            a, b = SPECIAL[key]
        elif key.upper() in KEYS:
            a, b = ord(key.upper()), KEYS[key.upper()]
        else:
            raise ValueError("Use a letter, digit, space, esc, enter or backspace")
        wait = int(args[1]) if len(args) == 2 else 40
        result = [("down", a, b), ("step", 3), ("up", a, b), ("step", wait)]
    elif mode == "step" and len(args) == 1:
        result = [(mode, int(args[0]))]
    elif mode in ("grab", "original", "levels") and not args:
        result = [(mode,)]
    elif mode in MOUSE and len(args) in (2, 3):
        result = [(mode, int(args[0]), int(args[1]))]
        if len(args) == 3:
            result.append(("step", int(args[2])))
    elif mode == "click" and 2 <= len(args) <= 5:
        x, y, *timing = map(int, args)
        wait, hold, pre = timing + [60, 4, 5][len(timing):]
        result = [("move", x, y), ("step", pre), ("press", x, y),
                  ("step", hold), ("release", x, y), ("step", wait)]
    else:
        raise ValueError("Use click, key, step, move, press, release, grab, original or levels")
    for op, *values in result:
        if op in EVENTS:
            validate_event(op, *values)
        if op == "step" and not 0 <= values[0] <= 20000:
            raise ValueError("Use 0 to 20000 presentations per step")
    return result


def batch(actions: list[str]) -> list[tuple]:
    if not isinstance(actions, list) or not 1 <= len(actions) <= 256:
        raise ValueError("Use 1 to 256 actions")
    ops = [item for line in actions for item in parse(line)]
    if sum(e[1] for e in ops if e[0] == "step") > 20000:
        raise ValueError("Use at most 20000 presentations per batch")
    if sum(e[0] in ("grab", "original") for e in ops) > 6:
        raise ValueError("Use up to 6 captures per batch")
    return ops


def replay_events(filename: Path, end: int, start: int = 1) -> list[tuple]:
    """Return deterministic events up to but excluding the end boundary."""
    if not 1 <= start <= end <= start + 1_000_000:
        raise ValueError("Invalid replay boundaries")
    events = []
    pos = start
    last = 1
    with filename.open(encoding="ascii") as trace:
        for line in trace:
            if not line.strip() or line.startswith("#"):
                continue
            frame, mode, a, b = line.split()
            frame, a, b = int(frame), int(a), int(b)
            if frame < last:
                raise ValueError("Input frames out of order")
            last = frame
            if frame >= end:
                break
            if frame < start:
                continue
            validate_event(mode, a, b)
            if frame > pos:
                events.append(("step", frame - pos))
            events.append((mode, a, b))
            pos = frame
    if end > pos:
        events.append(("step", end - pos))
    return events


def scratch(work: Path, *media: Path | None) -> Path:
    work = work.resolve()
    if any((p / ".git").exists() for p in [work, *work.parents]):
        raise ValueError("Choose a test directory outside Git")
    if any(p and work.is_relative_to(p.resolve()) for p in media):
        raise ValueError("Keep tests separate from the game and HD pack")
    work.mkdir(parents=True, exist_ok=True)
    return Path(tempfile.mkdtemp(prefix="session-", dir=work))


class Player:
    """A single headless process with a private clock and disposable profile."""

    def __init__(self, player: Path, game: Path, work: Path, hd: Path | None = None,
                 seed: Path | None = None, timeout: float = 90, *, trace_hd: bool = False):
        player, game = player.resolve(strict=True), game.resolve(strict=True)
        if hd:
            hd = hd.resolve(strict=True)
        if not player.is_file() or not (game / "NHC.EXE").is_file():
            raise ValueError("Expected the test player and owner-provided game")
        if not 1 <= timeout <= 3600:
            raise ValueError("Timeout must be between 1 and 3600 seconds")
        self.timeout = timeout
        self.hd = hd is not None
        self.root = scratch(work, game, hd)
        self.user = self.root / "user"
        self.user.mkdir()
        self.profile = self.user / "saves.ini"
        if seed:
            if not seed.is_file() or seed.stat().st_size > 64 * 1024 * 1024:
                raise ValueError("Expected a saves.ini file up to 64 MiB")
            self.profile.write_bytes(seed.read_bytes())
        self.env = {k: v for k, v in os.environ.items()
                    if not k.startswith(("NH_", "ONH_", "HLE_"))}
        self.env.update(NH_HEADLESS="1", SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy")
        if trace_hd and self.hd:
            self.env["ONH_TRACE"] = "1"
            self.env["ONH_TRACE_SOUND"] = "1"
        self.input = self.root / "input.txt"
        self.log = self.root / "game.log"
        self.frame = self.ms = self.mixed = self.nonzero = 0
        self.meter_start = self.live_start = 0
        self.movie = self.index = self.count = 0
        args = [player, game, self.user] + ([hd] if hd else [])
        with self.log.open("xb") as stderr:
            self.proc = subprocess.Popen(
                args, cwd=self.root, env=self.env, stdin=subprocess.PIPE,
                stdout=subprocess.PIPE, stderr=stderr,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            with self.deadline():
                self.read_frame(1)
            self.input.touch()
        except BaseException:
            self.close()
            raise

    @contextmanager
    def deadline(self):
        """Enforce the deadline even if a pipe is blocked in a system read."""
        expired = threading.Event()

        def stop():
            if self.proc.poll() is None:
                expired.set()
                self.proc.kill()
        timer = threading.Timer(self.timeout, stop)
        timer.daemon = True
        timer.start()
        try:
            yield
        finally:
            timer.cancel()
            timer.join()
            if expired.is_set():
                self.proc.wait(timeout=5)
                raise TimeoutError(f"Test hit its deadline at frame {self.frame}")

    def send(self, line: str):
        self.proc.stdin.write((line + "\n").encode("ascii"))
        self.proc.stdin.flush()

    def response(self, kind: str, n: int) -> list[int]:
        values = self.proc.stdout.readline(180).split()
        if not values:
            code = self.proc.wait(timeout=5)
            raise RuntimeError(f"Player exited with code {code} after frame {self.frame}. "
                               f"Check {self.log.name}")
        if len(values) != n + 1 or values[0] != kind.encode("ascii"):
            raise RuntimeError(f"Expected {kind} after frame {self.frame}. Check {self.log.name}")
        return list(map(int, values[1:]))

    def read_frame(self, expected: int):
        (self.frame, self.ms, self.movie, self.index, self.count,
         self.mixed, self.nonzero) = self.response("FRAME", 7)
        if self.frame != expected:
            raise RuntimeError(f"Expected frame {expected}, got {self.frame}")
        self.send("video")
        line = self.proc.stdout.readline(190).split()
        if len(line) != 11 or line[0] != b"VIDEO":
            raise RuntimeError("Expected VIDEO counters. Rebuild onh_session with this client")
        frames, movies, scenes, count, errors, reused, composites, kind, movie = map(int, line[1:-1])
        if (kind not in (0, 1, 2) or movies + scenes > frames or frames > self.frame
                or composites > movies):
            raise RuntimeError("Inconsistent presenter statistics")
        resource = None if line[-1] == b"-" else line[-1].decode("ascii")
        self.video = dict(presented=frames, movies=movies, scenes=scenes, placements=count,
                          errors=errors, reused=reused, composites=composites,
                          kind=("source", "scene", "movie")[kind],
                          resource=resource, movie_frame=movie if kind == 2 else None)

        self.send("handles")
        opened, closed, peak, failed = self.response("HANDLES", 4)
        if not (0 <= closed <= opened and opened - closed <= peak <= opened and failed >= 0):
            raise RuntimeError("Inconsistent guest handle counters")
        self.guest_handles = dict(opened=opened, closed=closed, live=opened-closed,
                                  peak=peak, failed=failed)

        self.send("sound")
        tracks, fx, music, movies = self.response("SOUND", 4)
        if min(fx, music, movies) < 0 or fx + music + movies > tracks:
            raise RuntimeError("Unexpected sound inventory")
        self.sound = dict(tracks=tracks, effects=fx, music=music, movies=movies)
        for channel in ("buffer", "stream"):
            supplied, matched, active, missed, bad, mixed, changed = self.response(channel.upper(), 7)
            if not (0 <= matched <= supplied and 0 <= missed <= active <= supplied
                    and missed <= supplied - matched and 0 <= changed <= mixed and bad >= 0):
                raise RuntimeError("Inconsistent sound counters")
            self.sound[channel] = dict(supplied=supplied, matched=matched, active=active,
                                       missed=missed, bad=bad, mixed=mixed, changed=changed)

    def status(self) -> dict:
        return dict(session=self.root.name, mode="hd" if self.hd else "original",
                    frame=self.frame, clock_ms=self.ms, mixed=self.mixed, nonzero=self.nonzero,
                    clip=self.movie, movie_frame=self.index, movie_length=self.count,
                    save_bytes=self.profile.stat().st_size if self.profile.is_file() else 0,
                    exit_code=self.proc.poll(), video=self.video, guest_handles=self.guest_handles,
                    sound=self.sound)

    def levels(self) -> dict:
        self.send("levels")
        peak, squares = self.response("LEVELS", 2)
        mixed = self.mixed - self.meter_start
        active = self.nonzero - self.live_start
        self.meter_start, self.live_start = self.mixed, self.nonzero
        return dict(frame=self.frame, samples=mixed, nonzero=active, peak=peak,
                    rms=round(math.sqrt(squares / (mixed * 2)), 2) if mixed else 0.0)

    def snapshot(self, original: bool) -> tuple[dict, bytes]:
        self.send("original" if original else "grab")
        w, h = self.response("RGB", 2)
        if (w, h) not in ((640, 480), (1280, 960)):
            raise RuntimeError(f"Unexpected game canvas {w} by {h}")
        data = self.proc.stdout.read(w*h*3)
        if len(data) != w*h*3:
            raise RuntimeError("Incomplete frame")
        from PIL import Image
        img = Image.frombytes("RGB", (w, h), data)
        name = f"f{self.frame:07d}{'-source' if original else ''}.png"
        buffer = io.BytesIO()
        img.save(buffer, format="PNG", compress_level=2)
        encoded = buffer.getvalue()
        (self.root / name).write_bytes(encoded)
        return dict(frame=self.frame, file=name, width=w, height=h, clip=self.movie,
                    movie_frame=self.index, video=self.video,
                    rgb_sha256=hashlib.sha256(data).hexdigest()), encoded

    def run(self, ops: list[tuple]) -> tuple[dict, list[bytes]]:
        images, meters, captures = [], [], []
        if self.proc.poll() is not None:
            raise RuntimeError("Start a new session")
        with self.deadline(), self.input.open("a", encoding="ascii", newline="\n") as trace:
            for mode, *args in ops:
                if mode in EVENTS:
                    validate_event(mode, *args)
                    event = f"{mode} {args[0]} {args[1]}"
                    trace.write(f"{self.frame} {event}\n")
                    trace.flush()
                    self.send(event)
                elif mode == "step":
                    count, = args
                    if count:
                        if not 1 <= count <= 1_000_000:
                            raise ValueError("Step out of range")
                        self.send(f"step {count}")
                        self.read_frame(self.frame + count)
                elif mode == "levels":
                    meters.append(self.levels())
                elif mode in ("original", "grab"):
                    meta, png = self.snapshot(mode == "original")
                    captures.append(meta)
                    images.append(png)
                else:
                    raise ValueError("Unknown operation")
        details = dict(**self.status(), captures=captures, levels=meters)
        with (self.root / "results.jsonl").open("a", encoding="utf-8") as result:
            result.write(json.dumps(details) + "\n")
        return details, images

    def checkpoint(self) -> Path:
        if not self.profile.is_file():
            raise ValueError("Save via the game's Options menu first")
        file = self.root / f"save-{self.frame}.ini"
        if not file.exists():
            temp = file.with_suffix(".tmp")
            temp.write_bytes(self.profile.read_bytes())
            temp.replace(file)
        return file

    def close(self):
        if self.proc.poll() is None:
            try:
                self.send("stop")
                self.proc.wait(timeout=5)
            except (OSError, subprocess.TimeoutExpired):
                self.proc.kill()
                self.proc.wait(timeout=5)
        # A closed Windows pipe can raise on flush after the child exits.
        # Preserve the original timeout, protocol error or exit status.
        for pipe in (self.proc.stdin, self.proc.stdout):
            with suppress(OSError):
                pipe.close()
        return self.proc.returncode

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()
