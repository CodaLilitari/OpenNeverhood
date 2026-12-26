"""Generate a local gallery of the PNGs in a completed artwork pack."""
import argparse
import csv
import json
import os
from pathlib import Path
import re
from urllib.parse import quote


def path_to(root, output):
    try:
        relative = os.path.relpath(root, output.parent)
    except ValueError:  # Different Windows volumes.
        return root.as_uri().rstrip("/") + "/"
    return quote(Path(relative).as_posix(), safe="/") + "/"


def generate(art, output):
    if any((p / ".git").exists() for p in (output, *output.parents)):
        raise ValueError("Keep the gallery outside Git")
    items = []
    known = set()
    live = {}
    with (art / "raster.tsv").open(encoding="ascii") as f:
        for row in csv.DictReader(f, delimiter="\t"):
            name = row["name"]
            if name in known or not re.fullmatch(r"[0-9A-FHISTM-]{1,64}", name):
                raise ValueError("Unexpected asset ID")
            known.add(name)
            w, h = int(row["w"]), int(row["h"])
            if w*h == 0:
                continue
            if not 0 < w <= 2048 or not 0 < h <= 1024:
                raise ValueError("Unexpected dimensions")
            if int(row["palette"]) == 0:
                if (art/"2x"/(name+".idx")).stat().st_size != 16*w*h:
                    raise ValueError("Wrong live texture size " + name)
                live[name] = (w, h)
                continue
            kind = ("frames" if row["clip"] != "-" else
                    "rooms" if (w, h) == (640, 480) else "images")
            if not (art/"2x"/(name+".png")).is_file():
                raise FileNotFoundError(name)
            items.append([name, w, h, kind, ""])
    coloured = set()
    for path in sorted((art/"rooms").glob("*/*.png")):
        room, name = path.parent.name, path.stem
        if room not in known or name not in live:
            raise ValueError("Unrecognised room variant")
        w, h = live[name]
        items.append([name, w, h, "colours", room])
        coloured.add(name)
    if not items:
        raise ValueError("No artwork to display")
    order = ["I-4086520E", "I-12C23307"]
    items.sort(key=lambda item: order.index(item[0]) if item[0] in order else len(order))
    doc = dict(items=items, base=path_to(art, output), live=len(live)-len(coloured))
    template = Path(__file__).with_name("gallery.html.in").read_text(encoding="utf-8")
    if template.count("__ARTWORK__") != 1:
        raise ValueError("Missing gallery template")
    data = json.dumps(doc, separators=(",", ":")).replace("<", "\\u003c")
    with output.open("x", encoding="utf-8", newline="\n") as f:
        f.write(template.replace("__ARTWORK__", data))
    print(f"Indexed {len(items)} PNGs, {doc['live']} textures need the game palette")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("graphics", type=Path)
    p.add_argument("output", type=Path)
    args = p.parse_args()
    generate(args.graphics.resolve(strict=True), args.output.resolve())
