"""Re-render live-palette artwork using room colours observed in an HD replay.

Keep the generic .idx files. A colour variant is optional, scoped to one room,
and only used while the participating palette slots match that room.
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from graphics import enhance, load_rows, read_data, verify_pixels

PROFILE = "general-v3-0.4-room-rgba-v1"


def observations(logs, rows):
    pairs = Counter()
    for path in logs:
        frame, bg, layers = None, None, set()
        with path.open("r", encoding="utf-8", errors="replace") as stream:
            for line in stream:
                if not line.startswith("[hd] "):
                    continue
                fields = line.split()
                if len(fields) < 4:
                    continue
                number, key, pos = fields[1:4]
                if number != frame:
                    if bg:
                        pairs.update((bg, layer) for layer in layers)
                    frame, bg, layers = number, None, set()
                row = rows.get(key)
                if not row or not row["active"]:
                    continue
                if row["palette"] == 0:
                    layers.add(key)
                elif ((row["w"], row["h"], pos) == (640, 480, "0,0")
                      and "mirrored" not in fields):
                    bg = key
        if bg:
            pairs.update((bg, layer) for layer in layers)
    return sorted(pair for pair, count in pairs.items() if count >= 2)


def run(args):
    root = args.graphics.resolve()
    if any((p / ".git").exists() for p in (root, *root.parents)):
        raise ValueError("Keep artwork outside Git")
    cv2.setNumThreads(1)
    rows = {r["name"]: r for r in load_rows(root)}
    pairs = observations(args.trace, rows)
    if not pairs:
        raise ValueError("No repeat observations in the supplied ONH_TRACE logs")
    model = None
    with (root / "raster.bin").open("rb") as stream:
        for room, name in pairs:
            row = rows[name]
            palette = read_data(stream, rows[room])[1].copy()
            payload, _, ids, opacity = read_data(stream, row)
            dest = root / "rooms" / room / (name + ".png")
            note = dest.with_suffix(".json")
            expected = dict(name=name, room=room, profile=PROFILE,
                            source=hashlib.sha256(palette.tobytes() + payload).hexdigest())
            if dest.exists() and note.exists():
                data = dest.read_bytes()
                expected["output"] = hashlib.sha256(data).hexdigest()
                if json.loads(note.read_text(encoding="utf-8")) != expected:
                    raise ValueError("Changed source or output " + name)
            else:
                if args.check or dest.exists() or note.exists():
                    raise ValueError("Missing or incomplete pair " + name)
                if model is None:
                    from restoration import Restore
                    model = Restore(args.weights, device=args.device)
                img = enhance(model, palette, ids, opacity, False)
                ok, encoded = cv2.imencode(".png", cv2.cvtColor(img, cv2.COLOR_RGBA2BGRA))
                if not ok:
                    raise ValueError("PNG compression failed")
                data = encoded.tobytes()
                expected["output"] = hashlib.sha256(data).hexdigest()
                dest.parent.mkdir(parents=True, exist_ok=True)
                with dest.open("xb") as f:
                    f.write(data)
                with note.open("x", encoding="utf-8") as f:
                    print(json.dumps(expected, indent=2), file=f)
            verify_pixels(data, ids, opacity, False)
    print(f"Checked {len(pairs)} colour variants across {len(set(p[0] for p in pairs))} rooms")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("graphics", type=Path)
    p.add_argument("weights", type=Path)
    p.add_argument("trace", type=Path, nargs="+")
    p.add_argument("--device", choices=["cuda", "cpu"], default="cuda")
    p.add_argument("--check", action="store_true")
    run(p.parse_args())
