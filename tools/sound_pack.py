"""Build a local, read-only extension to the game mixer. No audio is included."""
import argparse
import hashlib
import json
from pathlib import Path
from job_control import checkpoint
import re
import struct
import tempfile
import zlib

import numpy as np

from movies import check_output, digest

MAGIC = b"ONHAUD1\0"
BLOCK = 4096
STRIDE = 128
LIMIT = 1536 * 1024 * 1024


def markers(samples, number):
    # Keys are hints only. The mixer checks the original samples after each hit.
    runs = np.lib.stride_tricks.sliding_window_view(samples, 8)
    offsets = np.arange(0, len(runs), STRIDE)
    changes = np.flatnonzero(samples[1:] != samples[:-1])
    if len(changes):
        extra = np.clip([changes[0] - 3, changes[-1] - 3], 0, len(runs) - 1)
        offsets = np.unique(np.concatenate([offsets, extra]))
    windows = runs[offsets]
    mask = np.any(windows != windows[:, :1], axis=1)
    offsets = offsets[mask]
    windows = windows[mask].astype("<u2")
    keys = np.full(len(offsets), 2166136261, dtype="<u4")
    for column in windows.T:
        keys ^= column
        keys *= 16777619
    return np.column_stack((keys, np.full(len(keys), number), offsets)).astype("<u4")


def block_crcs(original, output, ratio):
    result = bytearray()
    for start in range(0, len(original), BLOCK * 2):
        end = start + BLOCK * 2
        crc = zlib.crc32(original[start:end])
        result.extend(struct.pack("<I", zlib.crc32(output[start * ratio:end * ratio], crc)))
    return result


def build(source, restored, destination, *, tracks=None):
    inventory = json.loads((source / "sources.json").read_text("utf8"))
    if tracks is not None:
        inventory = {key: inventory[key] for key in tracks}
    if destination.is_symlink() or destination.suffix.lower() != ".onh":
        raise ValueError("Expected a local .onh file")
    if destination.exists():
        with destination.open("rb") as existing:
            if existing.read(8) != MAGIC:
                raise ValueError("Refusing to replace an unrelated file")
    if not 0 < len(inventory) <= 4096:
        raise ValueError("Invalid sound inventory")
    check_output(destination.resolve().parent)
    records, parts = [], []
    for number, (name, row) in enumerate(sorted(inventory.items())):
        checkpoint(number + 1, len(inventory))
        if not re.fullmatch(r"[SMV]-[0-9A-F]{8}", name):
            raise ValueError("Bad track name")
        rate, count = row["rate"], row["frames"]
        base = source / f"{name}.pcm"
        up = restored / f"{name}.pcm"
        receipt = json.loads((restored / f"{name}.json").read_text("utf8"))
        if (rate not in (11025, 22050) or not 8 <= count <= 16_777_216
                or receipt.get("name") != name or receipt.get("rate") != rate
                or receipt["frames"] != count * (44100 // rate)
                or count * 2 != base.stat().st_size
                or count * 2 * (44100 // rate) != up.stat().st_size
                or digest(base) != row["sha256"] or receipt["source"] != row["sha256"]
                or receipt["playback"] != digest(up)):
            raise ValueError(f"Unverified data for {name}")
        parts.append(markers(np.fromfile(base, dtype="<i2"), number))
        records.append((name, rate, count, base, up, receipt["playback"]))
    index = np.concatenate(parts)
    index = index[np.lexsort((index[:, 2], index[:, 1], index[:, 0]))]
    if len(index) > 2_000_000:
        raise ValueError("Too many sound markers")
    size = 32 + 20 * len(records) + index.nbytes
    table = bytearray()
    for name, rate, count, _, _, _ in records:
        table += struct.pack("<5I", int(name[2:], 16), ord(name[0]), rate, count, size)
        size += 4 * ((count + BLOCK - 1) // BLOCK) + 2 * count * (1 + 44100 // rate)
        size = (size + 3) & ~3
        if size > LIMIT:
            raise ValueError("Sound pack exceeds mixer limit")
    table += index.tobytes()
    header = struct.pack("<8s6I", MAGIC, len(records), len(index), size,
                         zlib.crc32(table), BLOCK, STRIDE)
    # A failed build leaves the last complete pack available.
    with tempfile.NamedTemporaryFile(mode="wb", dir=destination.parent, delete=False) as f:
        temp = Path(f.name)
        try:
            f.write(header)
            f.write(table)
            for name, rate, count, base, up, expected in records:
                original, high = base.read_bytes(), up.read_bytes()
                if (hashlib.sha256(original).hexdigest() != inventory[name]["sha256"]
                        or hashlib.sha256(high).hexdigest() != expected):
                    raise ValueError(f"Input changed while packing {name}")
                f.write(block_crcs(original, high, 44100 // rate))
                f.write(original)
                f.write(high)
                f.write(bytes(-f.tell() % 4))
            if f.tell() != size:
                raise ValueError("Bad audio layout")
            f.close()
            temp.replace(destination)
        finally:
            f.close()
            temp.unlink(missing_ok=True)
    print(f"{len(records)} tracks, {len(index)} markers, {size} bytes, SHA-256 {digest(destination)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("restored", type=Path)
    parser.add_argument("destination", type=Path, help="HD/sound.onh")
    build(**vars(parser.parse_args()))
