"""Make an offline, draggable comparison from matching NH_CAPTURE pairs."""
import argparse
import base64
import json
from pathlib import Path
import struct
import zlib


def chunk(tag, raw):
    return (struct.pack(">I", len(raw)) + tag + raw
            + struct.pack(">I", zlib.crc32(tag + raw)))


def image(path, w, h):
    prefix = f"P6\n{w} {h}\n255\n".encode("ascii")
    if path.stat().st_size != len(prefix) + 3*w*h:
        raise ValueError(f"Expected a {w}x{h} capture in {path}")
    raw = path.read_bytes()
    if not raw.startswith(prefix):
        raise ValueError("Unexpected PPM header")
    # PNG Sub filter, applied to three unmodified RGB channels.
    encoded = bytearray()
    for y in range(h):
        start = len(prefix) + y*w*3
        row = raw[start:start+w*3]
        encoded.append(1)
        encoded.extend(row[:3])
        encoded.extend((a-b) & 255 for a, b in zip(row[3:], row))
    header = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
           + chunk(b"IDAT", zlib.compress(encoded)) + chunk(b"IEND", b""))
    return "data:image/png;base64," + base64.b64encode(png).decode("ascii")


def generate(output, scenes):
    if any((p / ".git").exists() for p in (output, *output.parents)):
        raise ValueError("Keep comparisons outside Git")
    template = Path(__file__).with_name("compare.html.in").read_text(encoding="utf-8")
    if template.count("__DATA__") != 1:
        raise ValueError("Missing comparison template")
    pairs = []
    for stem, label, caption, detail in scenes:
        pairs.append(dict(name=label, title=caption, info=detail,
                          src=image(Path(stem+"-source.ppm"), 640, 480),
                          hd=image(Path(stem+".ppm"), 1280, 960)))
    data = json.dumps(pairs, separators=(",", ":")).replace("<", "\\u003c")
    with output.open("x", encoding="utf-8", newline="\n") as f:
        f.write(template.replace("__DATA__", data))
    print(f"Packed {len(pairs)} pairs into {output.name}")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--scene", action="append", nargs=4, required=True,
                   metavar=("STEM", "LABEL", "CAPTION", "DETAIL"),
                   help="Read STEM-source.ppm and STEM.ppm from one game presentation")
    args = p.parse_args()
    generate(args.output.resolve(), args.scene)
