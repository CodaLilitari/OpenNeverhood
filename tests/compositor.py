"""Make a tiny synthetic HD pack in a fresh directory and exercise the player."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


def png(path, width, height, pixel):
    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload
                + struct.pack(">I", zlib.crc32(tag + payload)))
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    data = b"".join(b"\0" + b"".join(bytes(pixel(x, y)) for x in range(width))
                    for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
                     + chunk(b"IDAT", zlib.compress(data)) + chunk(b"IEND", b""))


def marker(width, height, offset, palette, name, samples):
    return (struct.pack("<HHQHBB", width, height, offset, palette, len(name), 1)
            + name + struct.pack("<HH8s", 0, 0, samples))


def fixture(root):
    art = root / "graphics"
    base = art / "2x"
    room = art / "rooms" / "I-B"
    base.mkdir(parents=True)
    room.mkdir(parents=True)
    palette = b"".join(bytes((20 + i % 180, 50, 100, 0)) for i in range(256))
    bg = bytes(1 + i % 61 for i in range(16*16))
    sprite = bytes(range(70, 100))
    backdrop = palette + bg + b"\xff"*len(bg)
    (art / "raster.bin").write_bytes(backdrop + sprite + b"\xff"*len(sprite))
    (art / "placements.bin").write_bytes(b"ONHP\x01\0\0\0" +
                                       marker(16, 16, 0, 1024, b"I-B", bg[:8]))
    # Three pixels wide. Horizontal spans cannot identify this sprite.
    (art / "vertical.bin").write_bytes(b"ONHV\x01\0\0\0" +
                                     marker(3, 10, len(backdrop), 0, b"I-C", sprite[:24:3]))
    png(base / "I-B.png", 32, 32, lambda x, y: (32, 70, 44, 255))
    png(room / "I-C.png", 6, 20, lambda x, y: (175+x, 130+y, 122, 255))
    (base / "I-C.idx").write_bytes(b"".join(
        bytes((v, v, 0, 255)) for y in range(20) for x in range(6)
        for v in [sprite[(y//2)*3 + x//2]]))


if __name__ == "__main__":
    dest = Path(sys.argv[2]).resolve(strict=True)
    if any((p / ".git").exists() for p in (dest, *dest.parents)):
        raise ValueError("Use an external test directory")
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        fixture(Path(tmp))
        subprocess.run([Path(sys.argv[1]).resolve(strict=True), tmp], check=True, timeout=30)
