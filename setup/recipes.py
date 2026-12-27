"""Turn the three public recipes into verified, resumable private packs."""
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import re
import sys
import tempfile

from build_player import sha256
from components import prepare, sources
from first_run import write_record, require_space, verify_retail

HERE = Path(__file__).resolve().parent
PACKS = (HERE if (HERE / "packs").is_dir() else HERE.parent) / "packs"
KINDS = ("graphics", "movies", "sound")


def recipe(kind):
    data = json.loads((PACKS / (kind + ".json")).read_bytes())
    if data["format"] != 1 or data["edition"] != sha256(HERE / "disc-us.json"):
        raise ValueError(f"The {kind} recipe belongs to a different game edition.")
    return data


def ready(root):
    hd = root / "HD"
    installed = hd / "installed.json"
    if not installed.is_file():
        return set()
    try:
        info = json.loads(installed.read_bytes())
        found = {k for k in KINDS if info["completed"].get(k) == sha256(PACKS / (k + ".json"))
                 and re.fullmatch("[a-f0-9]{64}", info["content"][k])}
        if not all((hd / "graphics" / p).is_file()
                   for p in ("placements.bin", "vertical.bin", "raster.bin", "2x/receipts.jsonl")):
            found.discard("graphics")
        if not (hd / "movies/04180001.avi").is_file():
            found.discard("movies")
        if not (hd / "sound.onh").is_file():
            found.discard("sound")
        return found
    except (ValueError, KeyError, AttributeError, OSError, TypeError):
        return set()


def check_art(path, rules, complete=False):
    text = (path / "raster.tsv").read_text("ascii")
    if (sha256(path / "raster.bin") != rules["raster_sha256"] or
            hashlib.sha256(text.encode("ascii")).hexdigest() != rules["index_sha256"]):
        raise ValueError("The exported graphics differ from this recipe.")
    if not complete:
        return
    items = {r["name"]: r for r in map(json.loads, (path / "2x/receipts.jsonl").read_bytes().splitlines())}
    if (len(items) != rules["fixed"] + rules["live"]
            or sum(r["kind"] == "png" for r in items.values()) != rules["fixed"]
            or any(r["profile"] != rules["profile"] for r in items.values())):
        raise ValueError("The HD artwork set is incomplete.")
    for room, layers in rules["rooms"].items():
        for key in layers:
            note = path / "rooms" / room / (key + ".json")
            record = json.loads(note.read_bytes())
            if (record["room"] != room or record["name"] != key or
                    record["profile"] != rules["room_profile"] or not note.with_suffix(".png").is_file()):
                raise ValueError(f"Missing scene colours for {key}.")


def check_movies(path, rules):
    count = 0
    for name, required in rules["clips"].items():
        note = json.loads((path / (name + ".json")).read_bytes())
        observed = [note[k] for k in ("bank", "source", "width", "height", "frames", "fps", "audio_streams")]
        if (observed != required or note["key"] != name or note["profile"] != rules["profile"]
                or (path / (name + ".avi")).stat().st_size != note["bytes"]):
            raise ValueError(f"Movie {name} differs from the checked recipe.")
        count += note["frames"]
    if count != rules["frames"] or len(rules["clips"]) != rules["films"]:
        raise ValueError("Incorrect movie count or duration.")


def check_recordings(path, rules):
    items = json.loads((path / "sources.json").read_bytes())
    decoded = {name: [r["rate"], r["frames"], r["sha256"]] for name, r in items.items()}
    if decoded != rules["recordings"]:
        raise ValueError("The decoded sound inventory differs from this recipe.")


def pack_digest(task, kind, path, *, reread=False, offset=2, span=96):
    """Seal the checked outputs. Verify files re-reads the actual media on demand."""
    if kind == "sound":
        task.progress(offset, "Checking restored sound")
        return sha256(path)
    rules = recipe(kind)
    if kind == "movies":
        if reread:
            check_movies(path, rules)
        entries = [(key + ".avi", json.loads((path / (key + ".json")).read_bytes())["output"])
                   for key in rules["clips"]]
    else:
        if reread:
            check_art(path, rules, True)
        entries = [(file, sha256(path / file)) for file in ("placements.bin", "vertical.bin")]
        for line in (path / "2x/receipts.jsonl").read_bytes().splitlines():
            item = json.loads(line)
            if not re.fullmatch(r"[A-Z0-9-]+", item["name"]) or item["kind"] not in ("idx", "png"):
                raise ValueError("Invalid artwork receipt.")
            entries.append((f"2x/{item['name']}.{item['kind']}", item["sha256"]))
        for room, layers in rules["rooms"].items():
            for key in layers:
                base = f"rooms/{room}/{key}"
                entries.append((base + ".png", json.loads((path / (base + ".json")).read_bytes())["output"]))
    digest = hashlib.sha256()
    previous = -1
    for i, (name, expected) in enumerate(sorted(entries)):
        task.check()
        # Each generator already verified its own files before activation.
        if reread:
            pct = offset + span * i // len(entries)
            if pct != previous:
                task.progress(pct, f"Checking {kind}  ·  {i+1:,} of {len(entries):,}")
                previous = pct
            if sha256(path / name) != expected:
                raise ValueError(f"{name} differs from the HD copy you built.")
        digest.update(f"{name}\t{expected}\n".encode("ascii"))
    return digest.hexdigest()


def targets_in(hd):
    return {k: hd / ("sound.onh" if k == "sound" else k) for k in KINDS}


def verify_packs(task):
    hd = task.root / "HD"
    receipt = hd / "installed.json"
    targets = targets_in(hd)
    present = {k for k, path in targets.items() if path.exists()}
    if not present and not receipt.exists():
        return
    complete = ready(task.root)
    if not complete or present != complete:
        raise ValueError("An HD pack is incomplete or belongs to a different version. Original still works.")
    record = json.loads(receipt.read_bytes())
    if set(record["completed"]) != complete:
        raise ValueError("An installed HD pack is missing.")
    step = 96 // len(complete)
    for n, key in enumerate(sorted(complete)):
        observed = pack_digest(task, key, targets[key], reread=True, offset=2 + n*step, span=step)
        if observed != record["content"][key]:
            raise ValueError(f"The {key} pack has changed. You can still play Original.")


def additional_space(base, parts, device):
    # Account for the selected optional tools and earlier successful downloads.
    # The film and graphics programs also leave free space during long runs.
    needed = reserve = 0
    for kind, name, row in sources(parts, device):
        if kind in ("wheel", "codec"):
            if (base / (name + "-" + row["sha256"][:16]) / "component.sha256").is_file():
                continue
            size = row["size"] // (1024 * 1024) + 1
            needed += (4700 if device == "cuda" else 560) if name == "torch" else 4 * size
            reserve = max(reserve, size)
        elif kind == "weights" and not (base / "weights" / name).exists():
            needed += row["size"] // (1024 * 1024) + 1
    pending = {"graphics": 1800, "movies": 17400, "sound": 2400}
    for key in parts:
        folder = base.parent / "making" / key
        existing = 0
        if folder.is_dir():
            # Only count files belonging to the corresponding batch.
            for sub, suffix in {"graphics": [("", "*.bin"), ("2x", "*.png"), ("2x", "*.idx")],
                                "movies": [("", "*.avi")],
                                "sound": [("input", "*.pcm"), ("output", "*.pcm"),
                                          ("output/masters", "*.wav")]}[key]:
                existing += sum(p.stat().st_size for p in (folder / sub).glob(suffix))
        needed += max(0, pending[key] - existing // 2**20)
    return needed + max(reserve, 5200 if "movies" in parts else 3200 if "graphics" in parts else 1100)


class Workshop:
    def __init__(self, task, retail, base, parts, device):
        self.task, self.retail, self.base, self.device = task, retail, base, device
        runtime = base / "components"
        task.progress(2, "Checking free space and previous work")
        require_space(base, additional_space(runtime, parts, device))
        self.paths, self.weights, self.tree, self.codec = prepare(task, runtime, parts, device)
        self.temp = base / "temp"
        self.temp.mkdir(exist_ok=True)
        self.env = {name: str(self.temp / sub) for name, sub in (
            ("TORCH_HOME", "torch"), ("MPLCONFIGDIR", "plots"), ("XDG_CACHE_HOME", "cache"),
            ("TORCHINDUCTOR_CACHE_DIR", "inductor"), ("NUMBA_CACHE_DIR", "numba"),
            ("TRITON_CACHE_DIR", "triton"), ("CUDA_CACHE_PATH", "cuda"))}
        self.env.update(HF_HUB_OFFLINE="1", HF_HUB_DISABLE_TELEMETRY="1", TQDM_DISABLE="1",
                        TRANSFORMERS_OFFLINE="1", NUMBA_NUM_THREADS="1", MKL_NUM_THREADS="1",
                        CUDA_MODULE_LOADING="LAZY")
        self.lo, self.hi = 22, 24
        self.step("probe", [device, *sorted(parts)], "Checking the local tools", 0, 100)

    def percent(self, value):
        return self.lo + (self.hi - self.lo) * value // 100

    def step(self, program, args, label, start, end=100):
        lo, hi = self.percent(start), self.percent(end)
        self.task.progress(lo, label)
        if program.endswith(".exe"):
            self.task.run([HERE / "bin" / program, *args], self.temp, 1800, self.env)
            return
        wheels = self.paths + ([str(self.tree)] if program == "probe" else [])
        self.task.run([sys.executable, "-I", "-B", "-u", "-X", "utf8", HERE / "run_tool.py",
                       program, json.dumps(wheels), *args], self.temp, extra=self.env, watch=(lo, hi, label))

    def graphics(self, folder, rules):
        if not folder.exists():
            with tempfile.TemporaryDirectory(dir=self.base) as tmp:
                fresh = Path(tmp) / "art"
                self.step("onh_assets.exe", [self.retail, fresh], "Unpacking the original artwork", 0)
                check_art(fresh, rules)
                for name, options in (("horizontal", []), ("vertical", ["--vertical"])):
                    self.step("placements", [fresh, *options], f"Indexing {name} details", 3)
                os.replace(fresh, folder)
        check_art(folder, rules)
        args = [folder, self.weights, "--device", self.device]
        self.step("graphics", args, "Restoring the artwork", 6, 80)
        rooms = [*args, "--recipe", PACKS / "graphics.json"]
        self.step("room_colors", rooms, "Restoring scene colours", 80, 91)
        self.step("graphics", [*args, "--check"], "Checking textures and silhouettes", 91, 98)
        self.step("room_colors", [*rooms, "--check"], "Checking room palettes", 98)
        check_art(folder, rules, True)
        return folder

    def movies(self, folder, rules):
        args = [self.retail, self.weights, folder, "--ffmpeg", self.codec / "ffmpeg.exe",
                "--ffprobe", self.codec / "ffprobe.exe", "--device", self.device,
                "--batch", "4" if self.device == "cuda" else "1"]
        self.step("movies", args, "Restoring the films", 0, 98)
        self.step("movies", [*args, "--check"], "Checking the films", 98)
        check_movies(folder, rules)
        return folder

    def sound(self, folder, rules):
        folder.mkdir(exist_ok=True)
        source, restored = folder / "input", folder / "output"
        if not source.exists():
            with tempfile.TemporaryDirectory(dir=folder) as tmp:
                fresh = Path(tmp) / "originals"
                self.step("onh_assets.exe", [self.retail, "--sound", fresh], "Unpacking the soundtrack", 0)
                os.replace(fresh, source)
        self.step("sound_sources", [self.retail, source, "--ffmpeg", self.codec / "ffmpeg.exe"],
                  "Reading film audio", 1, 4)
        check_recordings(source, rules)
        args = [source, restored, "--tree", self.tree, "--weights", self.weights, "--device", self.device,
                "--trials", str(rules["trials"]), "--mode", rules["profile"]]
        self.step("sounds", args, "Restoring sound and music", 4, 89)
        self.step("sounds", [*args, "--check"], "Checking audio timing", 89, 91)
        with tempfile.TemporaryDirectory(dir=folder) as tmp:
            report = Path(tmp) / "audit.json"
            self.step("sound_audit", [source, restored, report], "Checking loudness and peaks", 91, 97)
            os.replace(report, folder / "audit.json")
        result = folder / "sound.onh"
        self.step("sound_pack", [source, restored, result], "Preparing the sound mixer", 97, 99)
        self.step("onh_sound_test.exe", [result], "Testing the sound mixer", 99)
        return result


def restore(task, retail, selected, device):
    # Recheck the originals even when resuming a partial export.
    verify_retail(retail)
    if not selected or not selected <= set(KINDS):
        raise ValueError("Select a pack to make.")
    hd = task.root / "HD"
    base = task.root / "Workshop"
    for path in (base, hd, base / "making", base / "components"):
        path.mkdir(exist_ok=True)
        if path.resolve() != path:
            raise ValueError("The HD and Workshop directories must be local, ordinary folders.")
    completed = ready(task.root)
    targets = targets_in(hd)
    content = {}
    installed = hd / "installed.json"
    if installed.exists():
        record = json.loads(installed.read_bytes())
        if set(record["completed"]) != completed:
            raise ValueError("The installed HD set has changed. Check installed.json before rebuilding.")
        content = {k: record["content"][k] for k in completed}
    for key, path in targets.items():
        if key not in completed and path.exists():
            raise ValueError(f"Move the unrecognized {path.name} out of HD before rebuilding.")
    parts = selected - completed
    rules = {k: recipe(k) for k in parts}
    if parts:
        work = Workshop(task, retail, base, parts, device)
        queue = [k for k in KINDS if k in parts]
        for index, key in enumerate(queue):
            work.lo = 24 + 75 * index // len(queue)
            work.hi = 24 + 75 * (index + 1) // len(queue)
            task.progress(work.lo, f"Pack {index + 1} of {len(queue)}  ·  {rules[key]['title']}")
            make = {"graphics": work.graphics, "movies": work.movies, "sound": work.sound}[key]
            result = make(base / "making" / key, rules[key])
            content[key] = pack_digest(task, key, result, offset=work.hi)
            task.check()
            if targets[key].exists():
                raise ValueError(f"An existing {key} pack appeared. No files were replaced.")
            result.rename(targets[key])
            completed.add(key)
            try:
                receipt = {k: sha256(PACKS / (k + ".json")) for k in sorted(completed)}
                write_record(installed, {"completed": receipt, "content": content})
            except Exception:
                targets[key].rename(result)
                raise
    if not selected <= ready(task.root):
        raise ValueError("The HD installation did not pass the final check.")
    task.progress(100, "Your selected HD packs are ready")
