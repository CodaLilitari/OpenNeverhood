"""Compare pairs from NH_CAPTURE or the optional local playtest driver."""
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


def from_session(path, w, h):
    # Embed the exact bytes sent by the session, with no image resampling.
    from PIL import Image
    with Image.open(path) as img:
        if img.format != "PNG" or img.mode != "RGB" or img.size != (w, h):
            raise ValueError(f"Expected a {w}x{h} RGB session PNG in {path}")
        img.verify()
    return "data:image/png;base64," + base64.b64encode(path.read_bytes()).decode("ascii")


def pair(stem):
    # The round-trip runner can leave PNG previews alongside the raw PPMs.
    for extension, load in ((".ppm", image), (".png", from_session)):
        a = Path(stem + "-source" + extension)
        b = Path(stem + extension)
        if a.is_file() and b.is_file():
            return load(a, 640, 480), load(b, 1280, 960)
    raise ValueError(f"Expected a complete original and HD pair for {stem}")


def generate(output, scenes):
    if any((p / ".git").exists() for p in (output, *output.parents)):
        raise ValueError("Keep comparisons outside Git")
    template = Path(__file__).with_name("compare.html.in").read_text(encoding="utf-8")
    if template.count("__DATA__") != 1:
        raise ValueError("Missing comparison template")
    pairs = []
    for stem, label, caption, detail in scenes:
        source, rendered = pair(stem)
        pairs.append(dict(name=label, title=caption, info=detail, src=source, hd=rendered))
    data = json.dumps(pairs, separators=(",", ":")).replace("<", "\\u003c")
    with output.open("x", encoding="utf-8", newline="\n") as f:
        f.write(template.replace("__DATA__", data))
    print(f"Packed {len(pairs)} pairs into {output.name}")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("output", type=Path)
    p.add_argument("--scene", action="append", nargs=4, required=True,
                   metavar=("STEM", "LABEL", "CAPTION", "DETAIL"),
                   help="Read a STEM-source and STEM PPM or PNG pair from one presentation")
    args = p.parse_args()
    generate(args.output.resolve(), args.scene)
