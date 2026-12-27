"""Re-render live-palette artwork using room colours observed in an HD replay.

Keep the generic .idx files. A colour variant is optional, scoped to one room,
and only used while the participating palette slots match that room.
"""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
from job_control import checkpoint

PROFILE = "general-v3-0.4-room-rgba-v1"


def observations(logs, rows):
    pairs = Counter()
    for path in logs:
        frame, bg = None, None
        backgrounds, layers = set(), set()

        def record():
            # Current traces name the selected backdrop when the game's
            # colours agree. An older trace has no palette observations.
            for layer, room in layers:
                room = bg if room is None else room
                if room in backgrounds:
                    pairs[room, layer] += 1

        with path.open("r", encoding="utf-8", errors="replace") as stream:
            for line in stream:
                if not line.startswith("[hd] "):
                    continue
                fields = line.split()
                if len(fields) < 4:
                    continue
                number, key, pos = fields[1:4]
                if number != frame:
                    record()
                    backgrounds.clear()
                    layers.clear()
                    frame, bg = number, None
                row = rows.get(key)
                if not row or not row["active"]:
                    continue
                if row["palette"] == 0:
                    palette = next((f[8:] for f in fields[4:] if f.startswith("palette=")), None)
                    if palette != "-":
                        layers.add((key, palette))
                elif ((row["w"], row["h"], pos) == (640, 480, "0,0")
                      and "mirrored" not in fields):
                    bg = key
                    backgrounds.add(key)
        record()
    return sorted(pair for pair, count in pairs.items() if count >= 2)


def run(args):
    import cv2
    from graphics import enhance, load_rows, read_data, verify_pixels

    root = args.graphics.resolve()
    if any((p / ".git").exists() for p in (root, *root.parents)):
        raise ValueError("Keep artwork outside Git")
    cv2.setNumThreads(1)
    rows = {r["name"]: r for r in load_rows(root)}
    if getattr(args, "recipe", None):
        if args.trace:
            raise ValueError("Supply a recipe or traces, not both")
        recipe = json.loads(args.recipe.read_bytes())
        if recipe.get("room_profile") != PROFILE:
            raise ValueError("Unknown room recipe")
        pairs = sorted((room, name) for room, names in recipe["rooms"].items() for name in names)
        for room, name in pairs:
            base, layer = rows[room], rows[name]
            if (not base["active"] or not base["palette"] or not layer["active"]
                    or layer["palette"] or (base["w"], base["h"]) != (640, 480)):
                raise ValueError("Invalid room or layer in recipe")
    else:
        pairs = observations(args.trace, rows)
    if not pairs:
        raise ValueError("No repeat observations in the supplied ONH_TRACE logs")
    model = None
    skipped = 0
    checked = set()
    with (root / "raster.bin").open("rb") as stream:
        for index, (room, name) in enumerate(pairs, 1):
            checkpoint(index, len(pairs))
            row = rows[name]
            payload, _, ids, opacity = read_data(stream, row)
            # A fully covered bitmap can still be blitted with index 0
            # as a colour key. Baking that hidden index into a room RGB
            # texture can tint adjacent pixels, even with the right palette.
            if args.skip_opaque_zero and ((ids == 0) & (opacity != 0)).any():
                skipped += 1
                continue
            palette = read_data(stream, rows[room])[1].copy()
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
            checked.add(room)
    print(f"Checked {len(pairs) - skipped} colour variants across {len(checked)} rooms")
    if skipped:
        print(f"Skipped {skipped} pairs containing a covered zero index")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("graphics", type=Path)
    p.add_argument("weights", type=Path)
    p.add_argument("trace", type=Path, nargs="*")
    p.add_argument("--recipe", type=Path, help="Use a checked room list from packs/graphics.json")
    p.add_argument("--device", choices=["cuda", "cpu"], default="cuda")
    p.add_argument("--skip-opaque-zero", action="store_true",
                   help="omit pairs with a possible index-zero colour key from generation and checking")
    p.add_argument("--check", action="store_true")
    run(p.parse_args())
