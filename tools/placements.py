"""Index distinctive spans in private 1x rasters for the optional HD compositor."""
import argparse
import csv
from pathlib import Path
import struct
import numpy as np


def spans(idx, coverage):
    height, width = idx.shape
    if width < 8:
        return []
    # Sample evenly across a frame. Prefer opaque, high-variation spans. Every
    # candidate is checked against original pixels again at draw time.
    rows = np.unique(np.linspace(0, height - 1, min(height, 56), dtype=int))
    pixels = idx[rows]
    mask = ((coverage[rows] != 0) & (pixels != 0)).astype(np.int32)
    areas = np.pad(np.cumsum(mask, axis=1), [(0, 0), (1, 0)])
    valid = areas[:, 8:] - areas[:, :-8] == 8
    diff = np.abs(np.diff(pixels.astype(np.int16), axis=1))
    score = np.pad(np.cumsum(np.minimum(18, diff), axis=1), [(0, 0), (1, 0)])
    score = (score[:, 7:] - score[:, :-7]) * valid
    found = []
    seen = set()
    goal = 24 if width >= 400 else 12
    for region in np.array_split(np.arange(len(rows)), min(goal, len(rows))):
        scores = score[region, :]
        if scores.max() < 14:
            continue
        row, x = np.unravel_index(scores.argmax(), scores.shape)
        y = int(rows[region[row]])
        tag = idx[y, x:x+8].tobytes()
        if len(set(tag)) < 3 or tag in seen:
            continue
        seen.add(tag)
        found.append((int(x), y, tag))
    return found


def placed(path):
    result = set()
    with path.open("rb") as f:
        if f.read(8) != b"ONHP\x01\0\0\0":
            raise ValueError("Unexpected placement file")
        while header := f.read(16):
            _, _, _, _, length, markers = struct.unpack("<HHQHBB", header)
            name = f.read(length).decode("ascii")
            if (len(name) != length or length > 64 or markers > 32
                    or len(f.read(12*markers)) != 12*markers):
                raise ValueError("Bad placement record")
            result.add(name)
    return result


def build(root, vertical=False):
    if any((p / ".git").exists() for p in (root, *root.parents)):
        raise ValueError("Keep placement data outside Git")
    skip = placed(root / "placements.bin") if vertical else set()
    dest = root / ("vertical.bin" if vertical else "placements.bin")
    if dest.exists():
        raise FileExistsError(dest)
    tmp = dest.with_suffix(".partial")
    count = samples = 0
    with (root / "raster.tsv").open(encoding="ascii") as meta, \
            (root / "raster.bin").open("rb") as stream, tmp.open("xb") as out:
        out.write((b"ONHV" if vertical else b"ONHP") + struct.pack("<I", 1))
        for r in csv.DictReader(meta, delimiter="\t"):
            w, h, p, pos = [int(r[k]) for k in ("w", "h", "palette", "data")]
            if not (w and h and int(r["active"])) or r["name"] in skip:
                continue
            if not 0 < w <= 2048 or not 0 < h <= 1024 or p not in (0, 1024):
                raise ValueError("Unexpected frame metadata")
            stream.seek(pos + p)
            img = np.frombuffer(stream.read(2*w*h), np.uint8).reshape(2, h, w)
            if vertical:
                markers = [(y, x, tag) for x, y, tag in spans(img[0].T, img[1].T)]
            else:
                markers = spans(*img)
            if not markers:
                continue
            key = r["name"].encode("ascii")
            if len(key) > 64:
                raise ValueError("Unexpected name length")
            out.write(struct.pack("<HHQHBB", w, h, pos, p, len(key), len(markers)))
            out.write(key)
            for x, y, tag in markers:
                out.write(struct.pack("<HH8s", x, y, tag))
            count += 1
            samples += len(markers)
    tmp.rename(dest)
    print(f"Indexed {count} distinct rasters with {samples} placement markers")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("--vertical", action="store_true", help="Add a second index for narrow artwork")
    args = p.parse_args()
    build(args.source.resolve(), args.vertical)
