"""Pinned, opt-in downloads for local restoration. Never submit a game path or file."""
from __future__ import annotations

import json
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import tempfile
import time
import urllib.request
from urllib.parse import urlsplit
import zipfile

from build_player import sha256

HERE = Path(__file__).resolve().parent
LOCK = json.loads((HERE / "components.json").read_bytes())
MIB = 1024 * 1024


def sources(parts, device):
    groups = {"common", device}
    if parts.intersection({"graphics", "movies"}):
        groups.add("image")
    if "sound" in parts:
        groups.add("audio")
    for row in LOCK["wheels"]:
        if row["group"] in groups:
            yield "wheel", row["name"], row
    if parts.intersection({"movies", "sound"}):
        yield "codec", "FFmpeg", LOCK["ffmpeg"]
    if "image" in groups:
        for name, row in LOCK["picture_weights"].items():
            yield "weights", name, row
    if "audio" in groups:
        for name, row in LOCK["sound_weights"].items():
            yield "weights", name, row
        for name, row in LOCK["inference_files"].items():
            yield "source", name, dict(row, url=LOCK["inference_url"] + name)


def valid(path, spec):
    return (path.is_file() and not path.is_symlink() and path.stat().st_size == spec["size"]
            and sha256(path) == spec["sha256"])


def fetch(task, destination, spec, notify):
    """Only commit a verified file. Keep short transfers for Range resumption."""
    destination.parent.mkdir(parents=True, exist_ok=True)
    if destination.exists():
        if valid(destination, spec):
            return
        raise ValueError(f"Different file in the workshop. Move {destination.name} aside and try again.")
    task.check()
    need = spec["size"]
    part = destination.with_name(destination.name + ".part")
    if part.is_symlink() or (part.exists() and not part.is_file()):
        raise ValueError("Choose an ordinary local workshop folder.")
    have = part.stat().st_size if part.exists() else 0
    if not need:
        part.write_bytes(b"")
    if have < need:
        if urlsplit(spec["url"]).scheme != "https":
            raise ValueError("The component list requires HTTPS.")
        headers = {"User-Agent": "OpenNeverhood-Setup/1", "Accept-Encoding": "identity"}
        if have:
            headers["Range"] = f"bytes={have}-"
        req = urllib.request.Request(spec["url"], headers=headers)
        with urllib.request.urlopen(req, timeout=60) as response:
            if urlsplit(response.geturl()).scheme != "https":
                raise ValueError("The component provider redirected away from HTTPS.")
            if response.status == 200:
                have = 0
            elif (response.status != 206 or
                  not response.headers.get("Content-Range", "").startswith(f"bytes {have}-")):
                raise ValueError("Cannot resume this download.")
            last = -1.0
            with part.open("ab" if have else "wb") as f:
                while block := response.read(MIB):
                    task.check()
                    have += len(block)
                    if have > need:
                        raise ValueError(f"Different download size for {destination.name}")
                    f.write(block)
                    now = time.monotonic()
                    if now - last > 0.8 or have == need:
                        notify(have)
                        last = now
    if part.stat().st_size < need:
        raise ValueError("The download ended early. Try again to resume.")
    if not valid(part, spec):
        part.unlink()
        raise ValueError(f"Download failed verification for {destination.name}. Please try again.")
    os.replace(part, destination)


def unpack(task, archive, folder, codec):
    """Read only regular members of the pinned Windows builds. Run no install scripts."""
    folder.mkdir()
    with zipfile.ZipFile(archive) as z:
        for row in z.infolist():
            task.check()
            if row.is_dir():
                continue
            name = PurePosixPath(row.filename)
            if (not name.parts or name.is_absolute() or ".." in name.parts or ":" in row.filename
                    or "\\" in row.filename or stat.S_ISLNK(row.external_attr >> 16)):
                raise ValueError(f"Invalid component member {row.filename}")
            if codec:
                if name.name.lower() not in ("ffprobe.exe", "ffmpeg.exe", "license", "license.txt"):
                    continue
                name = PurePosixPath(name.name)
            elif name.parts[0].endswith(".data"):
                if name.parts[1] not in ("purelib", "platlib"):
                    continue
                name = PurePosixPath(*name.parts[2:])
            dst = folder.joinpath(*name.parts)
            dst.parent.mkdir(exist_ok=True, parents=True)
            with z.open(row) as src, dst.open("xb") as out:
                shutil.copyfileobj(src, out, MIB)
    if codec and not all((folder / f).is_file() for f in ("ffmpeg.exe", "ffprobe.exe")):
        raise ValueError("The expected Windows FFmpeg programs are missing.")


def prepare(task, base, parts, device):
    """Report the selected runtime paths. A CPU install can coexist with CUDA."""
    if device not in ("cpu", "cuda") or not parts or not parts <= {"movies", "sound", "graphics"}:
        raise ValueError("Choose at least one of the three HD recipes.")
    base.mkdir(parents=True, exist_ok=True)
    rows = list(sources(parts, device))
    source = base / "FlashSR"
    weights = base / "weights"
    installed = []
    total = sum(row["size"] for _, _, row in rows)
    done = 0
    codec = None
    for kind, name, row in rows:
        task.check()
        short = name if kind != "source" else "FlashSR"
        def notify(n):
            percent = 2 + int(20 * (done + n) / total)
            task.progress(percent, f"Preparing {short}  ·  {(done + n) / MIB:,.0f} of {total / MIB:,.0f} MB")
        if kind in ("wheel", "codec"):
            dest = base / (name + "-" + row["sha256"][:16])
            marker = dest / "component.sha256"
            if not marker.is_file():
                archive = base / (row["sha256"] + ".download")
                fetch(task, archive, row, notify)
                task.progress(2 + int(20 * (done + row["size"]) / total), f"Unpacking {name}")
                with tempfile.TemporaryDirectory(dir=base) as temp:
                    staged = Path(temp) / "unpack"
                    unpack(task, archive, staged, kind == "codec")
                    (staged / marker.name).write_text(row["sha256"], encoding="ascii")
                    os.replace(staged, dest)
                archive.unlink()
            if marker.read_text("ascii") != row["sha256"]:
                raise ValueError(f"Different version of {name} in the workshop.")
            if kind == "wheel":
                installed.append(str(dest))
            else:
                codec = dest
        else:
            path = (source if kind == "source" else weights) / name
            fetch(task, path, row, notify if kind != "source" else lambda n: None)
        done += row["size"]
    return installed, weights, source, codec
