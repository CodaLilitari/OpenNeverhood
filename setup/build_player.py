"""Compile the owner's PCRecomp translation with the portable Windows kit.

Only the game's handwritten host, headers and dependencies ship prebuilt.
The executable, function catalog, translation and dispatch table are private.
"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
PC = HERE / "pc"
CC = HERE / "cc" / "bin"
OBJ = HERE / "host"


def sha256(file):
    with file.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def patch(text, old, new):
    if text.count(old) != 1:
        raise ValueError("This translation differs from the supported US edition.")
    return text.replace(old, new)


def adjust(path):
    """Apply the same ABI changes as cmake/game.cmake in the private lift."""
    logs = {
        "0015": ("004306E7", "004307DC"),
        "0025": ("00450538", "00450DA5", "00450DE9"),
    }
    entries = {
        "0025": ("00451160", "00451180"),
        "0048": ("00492190",),
        "0049": ("00493A60",),
    }
    key = path.stem.removeprefix("recomp_")
    if key not in logs and key not in entries and key != "dispatch":
        return
    s = path.read_text("utf-8")
    if key in logs:
        s = "extern void onh_surface_count(void);\n" + s
        for address in logs[key]:
            target = f"RECOMP_CALL(sub_00451910); /* 0x{address}:"
            s = patch(s, target, target.replace("sub_00451910", "onh_surface_count"))
    for address in entries.get(key, ()):
        target = "void sub_" + address + "(void) {"
        s = patch(s, target, target.replace("sub_", "onh_original_"))
    if key == "dispatch":
        marker = "    {0x004424B0u, sub_004424B0},"
        s = patch(s, marker, "    {0x00442460u, sub_00442460},\n" + marker)
        s = patch(s, "recomp_dispatch_count = 10331u;",
                  "recomp_dispatch_count = sizeof recomp_dispatch_table / sizeof recomp_dispatch_table[0];")
        s = "extern void sub_00442460(void);\n" + s
    path.write_text(s, encoding="utf-8", newline="\n")


def translate(retail, scratch, run, progress):
    # No Git dependency. The kit already contains a pinned, allowlisted toolkit.
    # Invoke upstream analysis scripts under the embedded Python's isolated path.
    import baseline
    image = retail / "NHC.EXE"
    if sha256(image) != baseline.RETAIL:
        raise ValueError("The US September 1996 program is required.")
    baseline.check_location(scratch)
    catalog = scratch / "functions.json"
    pe = scratch / "pe.json"
    lift = scratch / "lift"
    python = [sys.executable, "-I", "-B", "-X", "utf8"]
    progress(24, "Reading the original program")
    run([*python, PC / "tools/pe/pe_analyze.py", image, "--json", pe, "--hash"], scratch)
    progress(28, "Mapping the game functions")
    run([*python, PC / "tools/disasm/disasm32.py", image, "--output", catalog, "--pe-json", pe], scratch)
    summary = json.loads(pe.read_text("utf-8"))
    data = json.loads(catalog.read_text("utf-8"))
    if (summary["sha1"] != "668c907684c55f330861010790a0ef731d7fd44a"
            or data["image_base"] != 0x400000 or data["stats"]["functions"] != 10331):
        raise ValueError("The catalog does not match this edition.")
    del data
    progress(35, "Translating 10,331 functions on this PC")
    # A separate process releases the analyzer's memory before starting Clang.
    run([*python, HERE / "build_player.py", "--lift", image, catalog, lift], scratch, 1200)
    return lift


def lift_image(image, catalog, folder):
    import baseline
    from drive32 import lift_image as upstream_lift
    if folder.exists() or sha256(image) != baseline.RETAIL:
        raise ValueError("Select a fresh build and the original program.")
    stats, addresses = upstream_lift(str(image), str(catalog), str(folder), split=200)
    unique = sorted(set(addresses))
    if len(unique) != 10331 or stats["errors"] or stats["files"] != 52:
        raise ValueError("PCRecomp could not build this edition.")
    baseline.write_abi(folder, unique)


def build(retail, scratch, target, run, progress):
    lift = translate(retail, scratch, run, progress)
    sources = [lift / f"recomp_{n:04}.c" for n in range(52)] + [lift / "recomp_dispatch.c"]
    objects = []
    for i, source in enumerate(sources):
        progress(44 + i * 45 // len(sources), f"Building the player  ·  {i + 1} of {len(sources)}")
        adjust(source)
        obj = scratch / (source.stem + ".obj")
        run([CC / "clang.exe", "-std=gnu11", "-D_WIN32_WINNT=0x0601", "-I", PC / "runtime/recomp32",
             "-O1", "-fwrapv", "-fno-strict-aliasing", "-ffp-contract=off", "-c", source, "-o", obj], scratch)
        objects.append(obj.name)
    progress(90, "Connecting the player to the renderer and sound mixer")
    libs = "SDL2_ttf SDL2 winpthread winmm ws2_32 shlwapi ole32 uuid SDL2_image " \
           "kernel32 user32 gdi32 winspool shell32 oleaut32 comdlg32 advapi32"
    run([CC / "clang++.exe", "-static-libstdc++", "-Wl,--no-insert-timestamp", "-s", *objects,
         OBJ / "play.obj", OBJ / "utf8.res", "-L", OBJ, "-lnh_host", "-lonh_presenter", "-lbcrypt",
         "-lonh_routines", "-lonh_core", "-lhle", "-lonh_archive", "-lblast",
         *["-l" + name for name in libs.split()], "-o", target], scratch)


if __name__ == "__main__":
    if len(sys.argv) != 5 or sys.argv[1] != "--lift":
        raise SystemExit("Start OpenNeverhood.exe to set up the game.")
    lift_image(*map(Path, sys.argv[2:]))
