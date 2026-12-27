"""Stage a Windows kit from known inputs. No retail, lift or restoration directories."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import zipfile
import tempfile

SETUP = Path(__file__).resolve().parent
ROOT = SETUP.parent
LOCK = json.loads((SETUP / "kit-lock.json").read_text("utf-8"))
ARCHIVES = {
    "libonh_core.a": "core",
    "libonh_routines.a": "routines",
    "libonh_presenter.a": "presenter.cpp",
    "libonh_archive.a": "archive.cpp",
    "libblast.a": "blast",
    "lab/libnh_host.a": "host streaming movies seek",
    "lab/libhle.a": ("bink d3d d3d_raster d3d_vulkan ddraw dinput eh32 gdi32 gdidc guest_mem "
                     "hle_path host host_lite kernel32 kernel32_crt kernel32_ext lz32 module mss "
                     "ole32 pe_loader present storage user32 winmm wsock32 screen posix scaler "
                     "advapi32 savefile dsound sound"),
}
UTILITIES = ("onh_assets.exe", "onh_verify_hd.exe", "onh_sound_test.exe")


def digest(path):
    with path.open("rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


def checked(path, sha):
    require(path.is_file() and not path.is_symlink() and digest(path) == sha,
            f"Missing or different input {path.name}")
    return path


def put(source, dest):
    require(not dest.exists() and not source.is_symlink(), dest)
    dest.parent.mkdir(exist_ok=True, parents=True)
    shutil.copyfile(source, dest)


def unpack(archive, name, dest):
    dest.parent.mkdir(exist_ok=True, parents=True)
    with archive.open(name) as source, dest.open("xb") as target:
        shutil.copyfileobj(source, target, 1024 * 1024)


def compiler(zip_path, app):
    cc = app / "cc"
    triple = "x86_64-w64-mingw32/"
    conly = ("clang.exe clang++.exe clang-23.exe ld.lld.exe libLLVM-23.dll libclang-cpp.dll "
             "libc++.dll libunwind.dll mingw32-common.cfg x86_64-pc-windows-gnu.cfg "
             "x86_64-w64-windows-gnu.cfg")
    libraries = ("advapi32 bcrypt c++ c++abi comdlg32 gdi32 kernel32 mingw32 mingwex moldname "
                 "msvcrt ole32 oleaut32 shell32 shlwapi unwind user32 uuid winmm winspool ws2_32")
    parts = ["LICENSE.TXT", *LOCK["compiler_headers"],
             "lib/clang/23/lib/windows/libclang_rt.builtins-x86_64.a",
             *("bin/" + x for x in conly.split()),
             *(triple + "lib/lib" + x + ".a" for x in libraries.split()),
             *(triple + "lib/" + x for x in ("crt2.o", "crtbegin.o", "crtend.o",
                                              "libunwind.dll.a", "libwinpthread.dll.a"))]
    with zipfile.ZipFile(zip_path) as z:
        prefix = zip_path.stem + "/"
        for name in parts:
            unpack(z, prefix + name, cc / name)
        for name in ("libc++.dll", "libunwind.dll", "libwinpthread-1.dll"):
            unpack(z, prefix + "bin/" + name, app / "bin" / name)
        for name in ("COPYING", "COPYING.MinGW-w64-runtime.txt", "COPYING.MinGW-w64.txt",
                     "COPYING.winpthreads.txt"):
            unpack(z, prefix + triple + "share/mingw32/" + name, app / "licenses/mingw" / name)


def interpreter(archives, app):
    path = app / "python"
    with zipfile.ZipFile(archives["python"]) as z:
        for name in z.namelist():
            if name in ("python313._pth", "python.cat", "pythonw.exe"):
                continue
            require(Path(name).name == name, name)
            unpack(z, name, path / name)
    for key in ("capstone", "pefile"):
        with zipfile.ZipFile(archives[key]) as z:
            for name in z.namelist():
                if re.fullmatch(r"(capstone/\w+\.py|capstone/lib/capstone\.dll|pefile\.py|ordlookup/\w+\.py)", name):
                    unpack(z, name, path / name)
                elif "/LICENSE" in name:
                    unpack(z, name, app / "licenses" / (key + ".txt"))
    (path / "python313._pth").write_text(
        "python313.zip\n.\n..\n../pc/tools/pe\n../pc/tools/disasm\n../pc/tools/lift\n",
        encoding="ascii")


def toolkit(args, app):
    archives = {}
    for name, spec in LOCK["downloads"].items():
        source = next((d / name for d in args.inputs if (d / name).is_file()), None)
        require(source is not None, f"Provide {name} from {spec['url']}")
        checked(source, spec["sha256"])
        key = name if name.endswith(".txt") else name.split("-")[0]
        archives[key] = source
        if key.startswith("SDL2"):
            with zipfile.ZipFile(source) as z:
                base = name.replace("-devel", "").removesuffix("-mingw.zip") + "/"
                x64 = base + "x86_64-w64-mingw32/"
                unpack(z, base + "LICENSE.txt", app / "licenses" / (key + ".txt"))
                unpack(z, x64 + "bin/" + key + ".dll", app / "bin" / (key + ".dll"))
                lib = "lib" + key + ".dll.a"
                unpack(z, x64 + "lib/" + lib, app / "host" / lib)
    compiler(archives["llvm"], app)
    for name, source in archives.items():
        if name.endswith(".txt"):
            put(source, app / "licenses" / name)
    interpreter(archives, app)
    for key in ("pcrecomp", "lab", "blast", "decoder"):
        for name, sha in LOCK[key].items():
            source = checked(getattr(args, key) / name, sha)
            if key == "pcrecomp":
                put(source, app / "pc" / name)
            elif key == "lab" and name.endswith(".py"):
                put(source, app / name)
            elif key == "lab" or name in ("LICENSE", "blast.h"):
                put(source, app / "licenses" / key / name)


def host(args, app):
    config = (args.build / "CMakeCache.txt").read_text("utf-8")
    require("ONH_KIT_ONLY:BOOL=ON" in config.splitlines(), "Use a separate ONH_KIT_ONLY build")
    for name, expected in ARCHIVES.items():
        file = args.build / name
        listing = subprocess.check_output([args.ar, "t", file], text=True, timeout=20)
        allowed = [(p if "." in p else p + ".c") + ".obj" for p in expected.split()]
        require(sorted(listing.splitlines()) == sorted(allowed), f"Unexpected object in {name}")
        put(file, app / "host" / file.name)
    put(args.build / "CMakeFiles/OpenNeverhood.dir/src/play.cpp.obj", app / "host/play.obj")
    put(args.build / "CMakeFiles/OpenNeverhood.dir/cmake/utf8.rc.obj", app / "host/utf8.res")
    for name in UTILITIES:
        put(args.build / name, app / "bin" / name)


def launcher(folder, csc, previews=False):
    shared = [str(csc), "/nologo", "/platform:x64", "/optimize+", "/codepage:65001",
              "/r:System.Drawing.dll", "/r:System.Windows.Forms.dll"]

    def compile_cs(*flags):
        subprocess.run([*shared, *flags, str(SETUP / "Art.cs")], cwd=folder, check=True, timeout=80)

    with tempfile.TemporaryDirectory(dir=folder) as cache:
        draw = Path(cache) / "Icon.exe"
        icon = Path(cache) / "Disc.ico"
        compile_cs("/out:" + str(draw), str(SETUP / "DiscIcon.cs"))
        subprocess.run([draw, icon], cwd=cache, timeout=15, check=True)
        gui = ["/win32icon:" + str(icon), "/win32manifest:" + str(SETUP / "app.manifest"),
               "/res:" + str(SETUP / "workshop.png") + ",workshop.png", str(SETUP / "Launcher.cs")]
        compile_cs("/target:winexe", "/out:OpenNeverhood.exe", *gui)
        if previews:
            compile_cs("/out:Probe.exe", "/main:OpenNeverhood.Probe", *gui,
                       str(ROOT / "tests/LauncherProbe.cs"))



PACK_NAMES = ("graphics.json", "movies.json", "sound.json")
PROGRAMS = ("first_run.py", "disc-us.json", "build_player.py", "components.py", "components.json",
            "recipes.py", "run_tool.py")
TOOLS = ("graphics", "job_control", "movies", "placements", "restoration", "room_colors",
         "sound_dsp", "sound_model", "sound_pack", "sound_sources", "sounds")


def assemble(args):
    root = args.out.resolve()
    require(not any((p / ".git").exists() for p in [root, *root.parents]), "Stage outside Git.")
    root.mkdir(parents=True)
    app = root / "app"
    for key, pin in LOCK["repositories"].items():
        for name, sha in pin.get("host", {}).items():
            checked(getattr(args, key) / name, sha)
    toolkit(args, app)
    host(args, app)
    for name in ("LICENSE", "LICENSE-ADDENDUM.md", "NOTICE"):
        put(ROOT / name, app / "licenses" / name)
    for name in ("kit-lock.json", "ARTWORK.md"):
        put(SETUP / name, app / "licenses" / name)
    for name in PROGRAMS:
        put(SETUP / name, app / name)
    for name in TOOLS:
        put(ROOT / "tools" / (name + ".py"), app / "tools" / (name + ".py"))
    put(ROOT / "tests/sound_audit.py", app / "tools/sound_audit.py")
    for name in PACK_NAMES:
        put(ROOT / "packs" / name, app / "packs" / name)
    put(SETUP / "Read me.txt", root / "Read me.txt")
    launcher(root, args.csc)
    inventory = {}
    for item in sorted(app.rglob("*")):
        if not item.is_file():
            continue
        name = item.relative_to(app).as_posix()
        require(not re.search(r"(?i)(\.blb|\.img|\.wav|\.smk|\.avi|\.png|\.s[a]?v|\.pth|\.pcm|\.onh|\.bin|"
                              r"/NHC\.exe|/Player\.exe|/functions\.json|/recomp_\d+\.c)$", name), name)
        if name.startswith(("host/", "bin/")):
            blob = item.read_bytes()
            require(not any(t in blob for t in (b"recomp_dispatch.c", b"recomp_0000.c",
                                                b"C:\\Users\\", str(ROOT).encode("utf-8"),
                                                ROOT.as_posix().encode("utf-8"))), name)
        inventory[name] = digest(item)
    (app / "kit.json").write_text(json.dumps({"format": 1, "files": inventory}, indent=2) + "\n",
                                  encoding="ascii", newline="\n")
    if args.zip:
        # Only these exact members, even if the launcher runs during packaging.
        archive = root.with_name(root.name + ".zip")
        members = ["OpenNeverhood.exe", "Read me.txt", "app/kit.json", *("app/" + n for n in inventory)]
        with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as z:
            for name in members:
                if name.startswith("app/") and name != "app/kit.json":
                    checked(root / name, inventory[name[4:]])
                z.write(root / name, "OpenNeverhood/" + name)
        with zipfile.ZipFile(archive) as z:
            require(z.testzip() is None and len(z.namelist()) == len(members), "ZIP verification failed.")
        print(archive.name, len(members), "files", archive.stat().st_size, "bytes", digest(archive))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("out", "build", "ar", "pcrecomp", "lab", "blast", "decoder", "csc"):
        parser.add_argument("--" + option, type=Path, required=True)
    parser.add_argument("--inputs", type=Path, nargs="+", required=True)
    parser.add_argument("--zip", action="store_true")
    assemble(parser.parse_args())
