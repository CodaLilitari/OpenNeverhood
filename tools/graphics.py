"""Make 2x sprite and background replacements, leaving the palette live where needed."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
from job_control import checkpoint
import shutil
import time

import cv2
import numpy as np

PROFILE = "general-v3-0.4-2x-rgba-indexmix-v1"
# A synthetic colour cube labels index boundaries during inference. It is never
# displayed. An indexed replacement stores two original indices and a blend.
labels = np.arange(256, dtype=np.uint16)
labels = np.stack([(labels & 7) * 36, ((labels >> 3) & 7) * 36,
                   (labels >> 6) * 85], axis=1).astype(np.uint8)


def load_rows(folder):
    with (folder / "raster.tsv").open(encoding="ascii") as f:
        for raw in csv.DictReader(f, delimiter="\t"):
            row = {k: v if k in {"name", "bank", "id", "clip", "event"} else int(v)
                   for k, v in raw.items()}
            if not row["name"] or any(c not in "0123456789ABCDEFHISTM-" for c in row["name"]):
                raise ValueError("Unexpected raster name")
            if row["w"] and row["h"]:
                yield row


def read_data(stream, row):
    w, h, p = row["w"], row["h"], row["palette"]
    if not (1 <= w <= 2048 and 1 <= h <= 1024 and p in (0, 1024)):
        raise ValueError("Bad raster dimensions or palette")
    stream.seek(row["data"])
    size = w * h
    payload = stream.read(p + 2*size)
    raw = np.frombuffer(payload, dtype=np.uint8)
    colors = raw[:p].reshape(-1, 4)[:, :3] if p else labels
    ids = raw[p:p+size].reshape(h, w)
    opacity = raw[p+size:].reshape(h, w)
    return payload, colors, ids, opacity


def extend(indices, opacity):
    # Fill transparent pixels from their closest opaque neighbours before
    # inference. Otherwise the unused key colour produces a visible fringe.
    if opacity.min() == 255 or opacity.max() == 0:
        return indices
    _, nearest = cv2.distanceTransformWithLabels(
        255-opacity, cv2.DIST_L2, 5, labelType=cv2.DIST_LABEL_PIXEL)
    palette = np.zeros(int(nearest.max())+1, dtype=np.uint8)
    palette[nearest[opacity != 0]] = indices[opacity != 0]
    return palette[nearest]


def indexed(indices, rgb, alpha):
    h, w = indices.shape
    original = np.repeat(np.repeat(indices, 2, axis=0), 2, axis=1)
    center = labels[original].astype(np.float32)
    target = rgb.astype(np.float32) - center
    weight = np.zeros(original.shape, dtype=np.float32)
    other = original.copy()
    score = (target * target).sum(axis=2)
    y, x = np.arange(2*h), np.arange(2*w)
    # Only adjacent, source-provided palette indices may contribute.
    for dy, dx in ((0, 1), (1, 0), (1, 1)):
        xs = np.clip(x//2 + dx * (2*(x % 2)-1), 0, w-1)
        ys = np.clip(y//2 + dy * (2*(y % 2)-1), 0, h-1)
        candidate = indices[ys[:, None], xs]
        diff = labels[candidate].astype(np.float32) - center
        amount = ((diff*target).sum(axis=2) / np.maximum(1, (diff*diff).sum(axis=2))).clip(0, 0.5)
        error = ((target - amount[:, :, None] * diff)**2).sum(axis=2)
        use = error < score
        score[use], weight[use], other[use] = error[use], amount[use], candidate[use]
    return np.stack((original, other, (weight*255).round().astype(np.uint8), alpha), axis=2)


def enhance(model, colors, indices, opacity, dynamic):
    ids = extend(indices, opacity)
    frame = model(colors[ids][None, ...], scale=2)[0]
    alpha = cv2.resize(opacity, None, fx=2, fy=2, interpolation=cv2.INTER_LINEAR)
    if dynamic:
        return indexed(ids, frame, alpha)
    return np.dstack((frame, alpha))


def verify_pixels(data, ids, opacity, dynamic):
    """Check on-disk alpha, geometry and live palette references without a GPU."""
    h, w = ids.shape
    if dynamic:
        if len(data) != 16*h*w:
            raise ValueError("Wrong index texture length")
        raw = np.frombuffer(data, np.uint8).reshape(2*h, 2*w, 4)
        if np.any(raw[..., 2] > 128):
            raise ValueError("Unexpected secondary weight")
        extended = extend(ids, opacity)
        if not np.array_equal(raw[::2, ::2, 0], extended):
            raise ValueError("Source index was replaced")
        centres = np.repeat(np.repeat(extended, 2, axis=0), 2, axis=1)
        if not np.array_equal(centres, raw[..., 0]):
            raise ValueError("Invalid subpixel source index")
        yy, xx = np.arange(2*h), np.arange(2*w)
        y1 = np.clip(yy//2 + 2*(yy % 2)-1, 0, h-1)
        x1 = np.clip(xx//2 + 2*(xx % 2)-1, 0, w-1)
        other = raw[..., 1]
        valid = ((other == centres) | (other == extended[y1[:, None], xx//2])
                 | (other == extended[(yy//2)[:, None], x1])
                 | (other == extended[y1[:, None], x1]))
        if not valid.all():
            raise ValueError("Blended index is not adjacent")
    else:
        raw = cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_UNCHANGED)
        if raw is None or raw.shape != (h*2, w*2, 4) or raw.dtype != np.uint8:
            raise ValueError("Unexpected PNG dimensions or type")
    expected = cv2.resize(opacity, (2*w, 2*h), interpolation=cv2.INTER_LINEAR)
    if not np.array_equal(raw[..., 3], expected):
        raise ValueError("Opacity differs from the source mask")


def render(args):
    root = args.source.resolve()
    if any((p / ".git").exists() for p in (root, *root.parents)):
        raise ValueError("Choose a private data directory outside Git")
    cv2.setNumThreads(1)
    items = list(load_rows(root))
    if args.only:
        items = [r for r in items if r["name"] in args.only]
        if len(items) != len(set(args.only)):
            raise ValueError("Unknown selection")
    directory = root / "2x"
    directory.mkdir(exist_ok=True)
    receipts = directory / "receipts.jsonl"
    previous = {}
    if receipts.exists():
        with receipts.open(encoding="utf-8") as f:
            for line in f:
                record = json.loads(line)
                previous[record["name"]] = record
    model = None
    now = time.monotonic()
    totals = {"png": 0, "idx": 0}
    with (root / "raster.bin").open("rb") as stream, receipts.open(
            "a", encoding="utf-8", newline="\n") as log:
        for seq, item in enumerate(items, start=1):
            checkpoint(seq, len(items))
            key, w, h = item["name"], item["w"], item["h"]
            dynamic = item["palette"] == 0
            ext = "idx" if dynamic else "png"
            totals[ext] += 1
            path = directory / (key + "." + ext)
            payload, colors, ids, mask = read_data(stream, item)
            src = hashlib.sha256(payload).hexdigest()
            if key in previous:
                receipt = previous[key]
                data = path.read_bytes()
                if (receipt["source"] != src or receipt["profile"] != PROFILE
                        or receipt["sha256"] != hashlib.sha256(data).hexdigest()
                        or receipt["w"] != 2*w or receipt["h"] != 2*h):
                    raise ValueError("Mismatched receipt " + key)
                if args.check:
                    verify_pixels(data, ids, mask, dynamic)
                continue
            if args.check or path.exists():
                raise ValueError("Missing receipt " + key)
            if seq % 100 == 1 and shutil.disk_usage(directory).free < 3 * 1024**3:
                raise RuntimeError("Less than three GiB of free space")
            if model is None:
                from restoration import Restore
                model = Restore(args.weights, device=args.device)
            enhanced = enhance(model, colors, ids, mask, dynamic)
            if enhanced.shape != (2*h, 2*w, 4):
                raise ValueError("Unexpected output dimensions")
            if dynamic:
                data = enhanced.tobytes()
            else:
                ok, png = cv2.imencode(".png", cv2.cvtColor(enhanced, cv2.COLOR_RGBA2BGRA),
                                       [cv2.IMWRITE_PNG_COMPRESSION, 2])
                if not ok:
                    raise RuntimeError("PNG compression failed")
                data = png.tobytes()
            temp = path.with_suffix(".partial")
            with temp.open("xb") as out:
                out.write(data)
            temp.rename(path)
            receipt = {"name": key, "source": src, "profile": PROFILE, "w": w*2, "h": h*2,
                       "kind": ext, "sha256": hashlib.sha256(data).hexdigest()}
            print(json.dumps(receipt, separators=(",", ":")), file=log, flush=True)
            if seq <= 3 or seq % 100 == 0:
                print(f'{seq}/{len(items)} {key} {time.monotonic()-now:.1f}s', flush=True)
    print(f'Checked {totals["png"]} RGBA textures and {totals["idx"]} dynamic textures')


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path, help="Private directory from onh_assets")
    p.add_argument("weights", type=Path)
    p.add_argument("--only", nargs="+")
    p.add_argument("--check", action="store_true")
    p.add_argument("--device", choices=["cuda", "cpu"], default="cuda")
    render(p.parse_args())
