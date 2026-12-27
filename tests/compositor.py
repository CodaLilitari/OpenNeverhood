"""Make a tiny synthetic HD pack in a fresh directory and exercise the player."""
import os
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


def marker(width, height, offset, palette, name, samples, x=0, y=0):
    return (struct.pack("<HHQHBB", width, height, offset, palette, len(name), 1)
            + name + struct.pack("<HH8s", x, y, samples))


def movies(root):
    # Lossless test pixels keep frame ordering and channel checks exact.
    def chunk(kind, contents):
        return kind + struct.pack("<I", len(contents)) + contents + b"\0" * (len(contents) & 1)

    def form(kind, indices, index=True, bad_offset=False):
        media, table = bytearray(b"movi"), bytearray()

        def add(tag, data):
            table.extend(struct.pack("<4sIII", tag, 16, len(media), len(data)))
            media.extend(chunk(tag, data))

        for i in indices:
            tile = root / "tile.png"
            png(tile, 3, 2, lambda x, y: (i + x, 11 + y, 49, 255))
            add(b"00dc" if i % 2 == 0 else b"00db", tile.read_bytes())
            add(b"01wb", b"odd")
        if bad_offset:
            struct.pack_into("<I", table, 8, 0xfffffff0)
        return chunk(b"RIFF", kind + chunk(b"LIST", media) + (chunk(b"idx1", table) if index else b""))

    ordered = form(b"AVI ", range(47))
    (root / "ordered.avi").write_bytes(ordered)
    # Leave the index intact but replace the tag on the second video packet.
    (root / "wrong-tag.avi").write_bytes(ordered.replace(b"00db", b"01wb", 1))
    bad_size = bytearray(ordered)
    struct.pack_into("<I", bad_size, ordered.index(b"00db") + 4, 1)
    (root / "wrong-size.avi").write_bytes(bad_size)
    (root / "stale.avi").write_bytes(form(b"AVI ", range(47), bad_offset=True))
    (root / "split.avi").write_bytes(
        form(b"AVI ", range(31)) + form(b"AVIX", range(31, 47), index=False))


def fixture(root):
    movies(root)
    # Legal packet boundaries, deliberately invalid MJPEG payload.
    movi = b"movi00dc" + struct.pack("<I", 4) + b"oops"
    form = b"AVI LIST" + struct.pack("<I", len(movi)) + movi
    (root / "incomplete.avi").write_bytes(b"RIFF" + struct.pack("<I", len(form)) + form)
    art = root / "graphics"
    base = art / "2x"
    room = art / "rooms" / "I-B"
    base.mkdir(parents=True)
    room.mkdir(parents=True)
    palette = b"".join(bytes((20 + i % 180, 50, 100, 0)) for i in range(256))
    bg = bytes(1 + i % 61 for i in range(16*16))
    sprite = bytearray(range(70, 100))
    sprite[22] = 0
    backdrop = palette + bg + b"\xff"*len(bg)
    # This animation carries room pixels around its moving part. Its first
    # row can identify the room even with the actual animation absent.
    partial = bg[226:234] + bg[242:246] + bytes([111]) + bg[247:250]
    packed = backdrop + sprite + b"\xff"*len(sprite)
    layers = packed + palette + partial + b"\xff"*len(partial)
    door = bytes(100 + i for i in range(12*12))
    sample = (struct.pack("<HHQHBB", 12, 12, len(layers), 1024, 3, 2) + b"S-D" +
              struct.pack("<HH8s", 0, 0, door[:8]) +
              struct.pack("<HH8s", 0, 4, door[48:56]))
    # One 3 by 7 sheet. Distinct tiles make an accidental read from the
    # previous row, next column, or original placement coordinates visible.
    sheet = bytearray(96 * 224)
    index = bytearray(16 * len(sheet))
    for tile in range(21):
        for y in range(10, 22):
            for x in range(8, 24):
                u, v = tile % 3 * 32 + x, tile // 3 * 32 + y
                ink = 101 + 2*tile + x-8 + 3*(y-10)
                sheet[v*96+u] = ink
                for k in range(2):
                    for j in range(2):
                        start = 4*((v*2+k)*192 + 2*u+j)
                        other = ink+1 if j else ink-1
                        if x == (23 if j else 8):
                            other = 0
                        index[start:start+4] = bytes([ink, other, 107, 255])
    (base / "I-FD.idx").write_bytes(index)
    data = layers + palette + door + b"\xff"*len(door)
    # The last tile can also vote for a mostly offscreen sheet. A black
    # backdrop must never let that larger rectangle become a scene layer.
    last = 202*96 + 72
    (art / "raster.bin").write_bytes(data + sheet + b"\xff"*len(sheet))
    (art / "placements.bin").write_bytes(b"ONHP\x01\0\0\0" +
                                       marker(16, 16, 0, 1024, b"I-B", bg[:8]) +
                                       marker(8, 2, len(packed), 1024, b"S-A", partial[:8]) +
                                       sample + marker(96, 224, len(data), 0, b"I-FD",
                                                        sheet[last:last+8], 72, 202))
    png(base / "S-D.png", 24, 24, lambda x, y: (16+x, 65, 209, 255))
    png(base / "S-A.png", 16, 4, lambda x, y: (195, 35, 45, 255))
    # Three pixels wide. Horizontal spans cannot identify this sprite.
    (art / "vertical.bin").write_bytes(b"ONHV\x01\0\0\0" +
                                     marker(3, 10, len(backdrop), 0, b"I-C", sprite[:24:3]))
    png(base / "I-B.png", 32, 32, lambda x, y: (32, 70, 44, 255))
    png(room / "I-C.png", 6, 20, lambda x, y: (175+x, 130+y, 122, 255))
    (base / "I-C.idx").write_bytes(b"".join(
        bytes((v, sprite[(y//2)*3+1], 128, 255)) if x==1 and y in (12, 14)
        else bytes((v, v, 0, 255)) for y in range(20) for x in range(6)
        for v in [sprite[(y//2)*3 + x//2]]))


def palettes(root, log):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
    from room_colors import observations

    if " palette=I-B" not in log or " palette=-" not in log:
        raise RuntimeError("Missing palette match or mismatch in placement log")
    # The generator accepts only 640x480 room names. Exercise the trace
    # reader independently of the small pixel fixture above.
    room = dict(active=True, palette=1024, w=640, h=480)
    layer = dict(active=True, palette=0)
    rows = {"I-B": room, "I-D": room, "I-C": layer, "I-E": layer}
    path = root / "trace.log"
    path.write_text(
        "[hd] 1 I-B 0,0\n[hd] 1 I-C 2,5 palette=I-B\n[hd] 1 I-C 3,3 palette=I-B\n"
        "[hd] 2 I-B 0,0\n[hd] 2 I-C 0,0 palette=-\n"
        "[hd] 3 I-B 0,0\n[hd] 3 I-C 3,3 palette=I-D\n"
        "[hd] 4 I-D 0,0\n[hd] 4 I-E 4,0 mirrored\n"
        "[hd] 5 I-D 0,0\n[hd] 5 I-E 4,0\n", encoding="utf-8")
    if observations([path], rows) != [("I-D", "I-E")]:
        raise RuntimeError("Wrong palette, duplicate pose or legacy log handling")
    with path.open("a", encoding="utf-8") as stream:
        stream.write("[hd] 6 I-B 0,0\n[hd] 6 I-D 0,0\n[hd] 6 I-C 3,3 mirrored palette=I-B\n")
    if observations([path], rows) != [("I-B", "I-C"), ("I-D", "I-E")]:
        raise RuntimeError("Ignored a confirmed room or lost the last frame")


if __name__ == "__main__":
    dest = Path(sys.argv[2]).resolve(strict=True)
    if any((p / ".git").exists() for p in (dest, *dest.parents)):
        raise ValueError("Use an external test directory")
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        fixture(Path(tmp))
        child = subprocess.run([Path(sys.argv[1]).resolve(strict=True), tmp], timeout=30,
                               env=dict(os.environ, ONH_TRACE="1"), stderr=subprocess.PIPE,
                               encoding="utf-8", errors="replace")
        if child.returncode:
            sys.stderr.write(child.stderr)
            child.check_returncode()
        palettes(Path(tmp), child.stderr)
