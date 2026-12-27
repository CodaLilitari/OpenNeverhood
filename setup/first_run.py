"""Local, transactional setup for the US Windows edition of OpenNeverhood."""
from __future__ import annotations

import argparse
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import traceback
import uuid
import zipfile

from build_player import build, sha256

APP = Path(__file__).resolve().parent
FILES = json.loads((APP / "disc-us.json").read_text("utf-8"))["files"]
INTRO = "63ed90a7b66d2e326844993a3a1e0d1b3224c4227063ce6346bdc29258be6486"
DLLS = ("SDL2.dll", "SDL2_image.dll", "SDL2_ttf.dll", "libwinpthread-1.dll", "libunwind.dll")
MIB = 1024 * 1024


class Stopped(Exception):
    pass


def show(key, *values):
    clean = (" ".join(str(v).split()) for v in values)
    print(key, *clean, sep="\t", flush=True)


def safe_dir(path):
    path = path.resolve()
    if path.parent == path or any((p / ".git").exists() for p in [path, *path.parents]):
        raise ValueError("Choose a writable folder outside Git, away from the original files.")
    return path


def require_space(folder, mib):
    free = shutil.disk_usage(folder).free // MIB
    if free < mib:
        raise ValueError(f"Need {mib:,} MB free for this step. This drive has {free:,} MB.")


def write_record(path, data):
    tmp = path.with_name(path.name + "." + uuid.uuid4().hex + ".tmp")
    with tmp.open("x", encoding="utf-8", newline="\n") as output:
        json.dump(data, output, indent=2)
        output.write("\n")
        output.flush()
        os.fsync(output.fileno())
    os.replace(tmp, path)


@contextmanager
def exclusive(root):
    import msvcrt
    with (root / ".open.lock").open("a+b") as f:
        f.seek(0)
        try:
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError:
            raise ValueError("Close the other setup or game using this folder first.") from None
        try:
            yield
        finally:
            f.seek(0)
            msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)


def cue_image(path):
    if path.stat().st_size > 16384:
        raise ValueError("Select the original BIN for this disc.")
    lines = path.read_text("utf-8-sig", errors="replace").splitlines()
    text = " ".join(line.strip() for line in lines
                    if line.strip() and not line.lstrip().upper().startswith("REM "))
    match = re.fullmatch(r'FILE\s+(?:"([^"]+)"|(\S+))\s+BINARY\s+TRACK\s+0?1\s+'
                         r'MODE1/(?:2352|2048)\s+INDEX\s+0?1\s+00:00:00', text, re.I)
    if not match:
        raise ValueError("Use a single MODE1 track beginning at zero, or choose the BIN directly.")
    name = match[1] or match[2]
    if re.search(r'[:/\\]', name) or Path(name).suffix.lower() not in (".bin", ".iso"):
        raise ValueError("The CUE must name a BIN or ISO beside it.")
    target = path.with_name(name)
    if not target.is_file() or target.resolve().parent != path.parent:
        raise ValueError("The matching BIN or ISO must be beside the CUE file.")
    return target


def verified(path, name):
    meta = FILES[name]
    if not path.is_file() or path.is_symlink() or path.stat().st_size != meta["size"]:
        raise ValueError(f"{name} is missing or has a different size. Use the September 1996 US disc.")
    if sha256(path) != meta["sha256"]:
        raise ValueError(f"{name} differs from the original. Use a clean September 1996 US copy.")


def verify_retail(retail, tick=lambda name, i: None):
    for i, name in enumerate(FILES):
        tick(name, i)
        verified(retail / name, name)


def import_original(source, out, progress):
    import import_disc
    source = source.resolve()
    if source.is_file() and source.suffix.lower() == ".cue":
        source = cue_image(source)
    if source.is_dir():
        # Offer both an ordinary folder of the eight files and a mounted CD.
        if source.name.upper() == "DATA" and (source.parent / "SETUP/NHC.EXE").is_file():
            source = source.parent
        flat = (source / "NHC.EXE").is_file()
        out.mkdir()
        for i, (subpath, name) in enumerate(import_disc.TARGETS.items()):
            progress(5 + i, f"Copying {name}")
            origin = source / (name if flat else subpath)
            if not origin.is_file() or origin.stat().st_size != FILES[name]["size"]:
                raise ValueError(f"Choose the disc root or a complete game folder. Check {name}.")
            with origin.open("rb") as src, (out / name).open("xb") as dest:
                shutil.copyfileobj(src, dest, MIB)
    elif source.is_file() and source.suffix.lower() in (".zip", ".bin", ".iso"):
        progress(5, "Reading the disc without mounting it")
        if source.stat().st_size > 950 * MIB:
            raise ValueError("Choose one original CD image.")
        try:
            import_disc.extract(source, out)
        except (ValueError, RuntimeError, OSError, zipfile.BadZipFile, EOFError) as exc:
            raise ValueError(f"Cannot import this disc. {exc}") from exc
    else:
        raise ValueError("Select a BIN, CUE, ISO, ZIP with one disc, or the original game folder.")
    verify_retail(out, lambda name, i: progress(14 + i, f"Checking the original {name}"))


def checked_manifest(detailed=False):
    text = (APP / "kit.json").read_bytes()
    files = json.loads(text)["files"]
    for name, digest in files.items():
        # Only the installer needs the compiler, host objects and translator.
        # Playback and HD builds also use the top-level scripts and lock files.
        if not detailed and "/" in name and not name.startswith(("bin/", "packs/", "tools/")):
            continue
        item = APP / name
        if not item.is_file() or item.is_symlink() or sha256(item) != digest:
            raise ValueError(f"The setup kit has changed. Extract a fresh ZIP. Check {name}.")
    return hashlib.sha256(text).hexdigest()


def installed(root):
    active = root / "active.json"
    if not active.is_file():
        return None
    try:
        name = json.loads(active.read_bytes())["copy"]
        if isinstance(name, str) and re.fullmatch(r"[0-9a-f]{32}", name):
            folder = root / "copies" / name
            if folder.resolve().parent == root / "copies" and (folder / "Player.exe").is_file():
                return folder
    except (KeyError, TypeError, ValueError, OSError):
        pass
    return None


def check_copy(folder, kit):
    if folder is None:
        raise ValueError("Set up the game with the original disc first.")
    report = json.loads((folder / "receipt.json").read_text("utf-8"))
    if report["kit"] != kit:
        raise ValueError("Rebuild for this version. Leave the source blank to use your installed copy.")
    verify_retail(folder / "retail")
    for name in ["Player.exe", *DLLS]:
        if sha256(folder / name) != report["files"][name]:
            raise ValueError(f"{name} changed. Use Rebuild to make a new player.")


class Task:
    def __init__(self, root, log, stop):
        self.root, self.log, self.stop = root, log, stop

    def check(self):
        if self.stop and self.stop.is_file():
            raise Stopped()

    def progress(self, value, label):
        self.check()
        show("progress", value, label)
        print(f"{value}% {label}", file=self.log, flush=True)

    def run(self, args, cwd, timeout=600, extra=None, watch=None):
        self.check()
        env = dict(os.environ)
        for key in ("COMPILER_PATH", "CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH", "LIBRARY_PATH",
                    "CCC_OVERRIDE_OPTIONS", "PYTHONHOME", "PYTHONPATH"):
            env.pop(key, None)
        env.update(TMP=str(cwd), TEMP=str(cwd), TMPDIR=str(cwd), PYTHONDONTWRITEBYTECODE="1",
                   OPENBLAS_NUM_THREADS="1", OMP_NUM_THREADS="1", PYTHONUTF8="1")
        if extra:
            env.update(extra)
        pulse = cwd / "resource.txt"
        if watch:
            pulse.unlink(missing_ok=True)
            env["ONH_WORKSHOP_PROGRESS"] = str(pulse)
            if self.stop:
                env["ONH_WORKSHOP_CANCEL"] = str(self.stop)
        self.log.flush()
        with subprocess.Popen(args, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                              stdout=self.log, stderr=subprocess.STDOUT) as result:
            try:
                if watch:
                    start, end, label = watch
                    previous = 0
                    while result.poll() is None:
                        try:
                            result.wait(timeout=1.2)
                        except subprocess.TimeoutExpired:
                            try:
                                done, total = map(int, pulse.read_text("ascii").split())
                            except (ValueError, OSError):
                                continue
                            if previous < done <= total:
                                previous = done
                                pct = start + int((end - start) * (done - 1) / total)
                                show("progress", pct, f"{label}  ·  {done:,} of {total:,}")
                else:
                    result.wait(timeout=timeout)
            except BaseException:
                result.kill()
                result.wait()
                raise
        self.check()
        if result.returncode:
            raise ValueError(f"{Path(args[0]).name} stopped with code {result.returncode}. See setup.log.")
        self.check()

    def install(self, source):
        self.progress(1, "Checking the setup kit")
        key = checked_manifest(True)
        old = installed(self.root)
        if not source and not old:
            raise ValueError("Select your original copy to begin.")
        require_space(self.root, 1100)
        copies = self.root / "copies"
        copies.mkdir(exist_ok=True)
        if copies.resolve() != copies:
            raise ValueError("Use a regular installation folder.")
        # Nothing under the current copy or the save folder is an output.
        with tempfile.TemporaryDirectory(prefix="making-", dir=copies) as temp:
            base = Path(temp)
            dest, scratch = base / "copy", base / "work"
            dest.mkdir()
            scratch.mkdir()
            retail = dest / "retail"
            origin = Path(source) if source else old / "retail"
            import_original(origin, retail, self.progress)
            for name in DLLS:
                shutil.copyfile(APP / "bin" / name, dest / name)
            build(retail, scratch, dest / "Player.exe", self.run, self.progress)
            self.progress(94, "Testing the first 57 frames in a separate profile")
            profile = scratch / "new"
            profile.mkdir()
            picture = scratch / "intro.ppm"
            test = dict(NH_HEADLESS="1", NH_FRAMES="57", NH_CAPTURE=str(picture),
                        SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software")
            self.run([dest / "Player.exe", "retail", profile], dest, 150, test)
            if not picture.is_file() or sha256(picture) != INTRO:
                raise ValueError("The opening frame did not match. The existing copy is unchanged.")
            self.progress(98, "Saving the verified installation")
            files = {name: sha256(dest / name) for name in ["Player.exe", *DLLS]}
            write_record(dest / "receipt.json", dict(kit=key, files=files, intro=INTRO))
            name = uuid.uuid4().hex
            os.replace(dest, copies / name)
            write_record(self.root / "active.json", {"copy": name})
        show("progress", 100, "Ready to play")

    def active(self):
        self.progress(1, "Checking your installed program and seven banks")
        folder = installed(self.root)
        check_copy(folder, checked_manifest())
        return folder

    def play(self, mode, proof=False):
        folder = self.active()
        command = [folder / "Player.exe", "retail", "../../Saves"]
        parts = set()
        if mode != "original":
            from recipes import ready
            parts = ready(self.root)
            if not parts:
                raise ValueError("Make your HD packs first, or choose Original.")
            command.append("../../HD")
        self.progress(97, "Opening the game" if not proof else "Testing the player")
        env = dict(os.environ)
        for name in ("NH_HEADLESS", "NH_FRAMES", "NH_CAPTURE", "NH_CAPTURE_SOURCE", "NH_INPUT",
                     "ONH_TRACE_SOUND", "ONH_TRACE", "ONH_ORIGINAL_AUDIO",
                     "ONH_ORIGINAL_GRAPHICS", "ONH_ORIGINAL_MOVIES"):
            env.pop(name, None)
        # An unfinished or outdated pack on disk must not be picked up merely
        # because a different pack completed successfully.
        if mode == "picture" or "sound" not in parts:
            env["ONH_ORIGINAL_AUDIO"] = "1"
        if "graphics" not in parts:
            env["ONH_ORIGINAL_GRAPHICS"] = "1"
        if "movies" not in parts:
            env["ONH_ORIGINAL_MOVIES"] = "1"
        temp = self.root / "Temp"
        temp.mkdir(exist_ok=True)
        env.update(TEMP=str(temp), TMP=str(temp))
        if proof:
            command[2] = "../../Temp/Test"
            env.update(NH_HEADLESS="1", NH_FRAMES="57", SDL_AUDIODRIVER="dummy", SDL_VIDEODRIVER="dummy",
                       SDL_RENDER_DRIVER="software", ONH_TRACE="1", ONH_TRACE_SOUND="1")
        with (self.root / "last-game.log").open("wb") as log:
            game = subprocess.Popen(command, cwd=folder, env=env, stdin=subprocess.DEVNULL,
                                    stdout=log, stderr=subprocess.STDOUT)
            show("started", game.pid)
            try:
                rc = game.wait(timeout=180 if proof else None)
            except subprocess.TimeoutExpired:
                game.kill()
                game.wait()
                raise ValueError("Player test timed out. See last-game.log.") from None
        if rc:
            raise ValueError(f"The game stopped with code {rc}. See last-game.log in your data folder.")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("action", choices=["status", "install", "verify", "play", "test", "hd"])
    p.add_argument("--source", default="")
    p.add_argument("--library", type=Path, default=APP.parent / "OpenNeverhood Data")
    p.add_argument("--mode", choices=["original", "hd", "picture"], default="original")
    p.add_argument("--session", default="")
    p.add_argument("--parts", nargs="+", choices=["graphics", "movies", "sound"],
                   default=["graphics", "movies", "sound"])
    p.add_argument("--device", choices=["cpu", "cuda"], default="cpu")
    p.add_argument("--download-components", action="store_true")
    args = p.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    root = safe_dir(args.library)
    if args.action == "status":
        current = installed(root)
        state = "empty"
        if current:
            state = "previous"
            try:
                info = json.loads((current / "receipt.json").read_bytes())
                if info["kit"] == sha256(APP / "kit.json"):
                    state = "ready"
            except (KeyError, ValueError, OSError):
                pass
        from recipes import ready
        show("state", state, ",".join(sorted(ready(root))) or "normal")
        return 0
    root.mkdir(parents=True, exist_ok=True)
    if args.session and not re.fullmatch("[0-9a-f]{32}", args.session):
        raise ValueError("Invalid session.")
    stop = root / ("cancel-" + args.session) if args.session else None
    with exclusive(root), (root / "setup.log").open("w", encoding="utf-8") as log:
        task = Task(root, log, stop)
        try:
            if args.action == "install":
                task.install(args.source)
            elif args.action == "hd":
                from recipes import restore
                if not args.download_components:
                    raise ValueError("The HD recipes download tools and model weights. Confirm in the launcher.")
                restore(task, task.active() / "retail", set(args.parts), args.device)
            elif args.action == "verify":
                from recipes import verify_packs
                task.active()
                verify_packs(task)
                show("progress", 100, "The player, originals and installed packs passed verification")
            else:
                task.play(args.mode, args.action == "test")
        except Stopped:
            show("stopped", "Stopped after the current step. Your saves are unchanged.")
            return 2
        except (Exception, SystemExit) as e:
            traceback.print_exc(file=log)
            show("error", str(e) or "Setup stopped. Check setup.log.")
            return 1
        finally:
            if stop:
                stop.unlink(missing_ok=True)
    return 0


if __name__ == "__main__":
    try:
        code = main()
    except Exception as error:
        show("error", str(error) or "Unable to open the installation folder.")
        code = 1
    sys.exit(code)
