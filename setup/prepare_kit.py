"""Build the Windows launcher ZIP from open dependencies without owning the game.

Run in 64-bit Windows with Python 3.11+, CMake, Ninja and the .NET Framework
C# compiler. Supply a fresh workspace outside all checkouts. Only the explicit
--download option permits fetching the pinned public build inputs.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import sys
import tempfile
import urllib.request
from urllib.parse import urlsplit
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import assemble

LOCK = assemble.LOCK


def receive(name, spec, target, mirrors, online):
    if target.is_file():
        return assemble.checked(target, spec["sha256"])
    target.parent.mkdir(parents=True, exist_ok=True)
    for directory in mirrors:
        original = directory / name
        if original.is_file():
            return assemble.checked(original, spec["sha256"])
    if not online:
        raise ValueError(f"Provide {name} from {spec['url']} or pass --download.")
    print(f"Downloading {name}", flush=True)
    if urlsplit(spec["url"]).scheme != "https":
        raise ValueError("Expected an HTTPS download")
    with tempfile.TemporaryDirectory(dir=target.parent) as temp:
        local = Path(temp) / "transfer"
        with urllib.request.urlopen(spec["url"], timeout=90) as response, local.open("xb") as f:
            if urlsplit(response.geturl()).scheme != "https":
                raise ValueError("Expected an HTTPS download")
            shutil.copyfileobj(response, f, 1024 * 1024)
        assemble.checked(local, spec["sha256"])
        local.rename(target)
    return target


def collect(args, workspace):
    cache = workspace / "cache"
    archives = {k: receive(k, v, cache / k, args.inputs, args.download)
                for k, v in LOCK["downloads"].items()}
    roots, files = {}, []
    for key, pin in LOCK["repositories"].items():
        dest = workspace / "source" / key
        roots[key] = dest
        local = getattr(args, key)
        hashes = {**LOCK[key], **pin.get("host", {})}
        for name, digest in sorted(hashes.items()):
            url = pin["root"] + pin.get("paths", {}).get(name, name)
            target = dest / name
            src = receive(name, {"url": url, "sha256": digest}, cache / key / name,
                          [local] if local else [], args.download)
            files.append((src, target))
    for src, target in files:
        assemble.put(src, target)
    return archives, roots


def unpack(archives, workspace):
    llvm = workspace / "compiler"
    sdl = workspace / "SDL"
    for name, path in archives.items():
        compiler = name.startswith("llvm-")
        if compiler:
            prefix = path.stem + "/"
        elif name.startswith("SDL2"):
            prefix = name.replace("-devel", "").removesuffix("-mingw.zip") + "/x86_64-w64-mingw32/"
        else:
            continue
        with zipfile.ZipFile(path) as z:
            for row in z.infolist():
                if row.is_dir() or not row.filename.startswith(prefix):
                    continue
                rel = row.filename[len(prefix):]
                if (not rel or PurePosixPath(rel).is_absolute() or ".." in PurePosixPath(rel).parts
                        or ":" in rel or "\\" in rel):
                    raise ValueError(f"Unexpected member {row.filename}")
                if not compiler and not rel.startswith(("include/", "lib/libSDL")):
                    continue
                dest = (llvm if compiler else sdl) / rel
                if not dest.exists():
                    assemble.unpack(z, row.filename, dest)
    return llvm / "bin", sdl


def build(args):
    work = args.workspace.resolve()
    if any((p / ".git").exists() for p in (work, *work.parents)):
        raise ValueError("Choose a fresh workspace outside Git.")
    if os.name != "nt" or sys.maxsize <= 2**32:
        raise ValueError("Building the portable kit requires Windows x64.")
    if work.exists() and any(x.name != "cache" for x in work.iterdir()):
        raise ValueError("Choose a new workspace. You may reuse a verified cache directory.")
    work.mkdir(parents=True, exist_ok=True)
    temp = work / "cache/temp"
    temp.mkdir(exist_ok=True, parents=True)
    os.environ.update(TEMP=str(temp), TMP=str(temp), TMPDIR=str(temp),
                      PYTHONDONTWRITEBYTECODE="1")
    tempfile.tempdir = str(temp)
    csc = Path(os.environ["WINDIR"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
    if not csc.is_file():
        raise ValueError("Missing the .NET Framework compiler.")
    archives, roots = collect(args, work)
    cc, sdl = unpack(archives, work)
    directory = work / "native"
    kit = work / "OpenNeverhood-win64"
    # Use the pinned toolchain for the host as well as the private first run.
    flags = "-O1 -fwrapv -fno-strict-aliasing -ffp-contract=off"
    config = dict(CMAKE_C_COMPILER=cc / "clang.exe", CMAKE_CXX_COMPILER=cc / "clang++.exe",
                  CMAKE_RC_COMPILER=cc / "windres.exe", CMAKE_SYSTEM_NAME="Windows",
                  CMAKE_MAKE_PROGRAM=args.ninja, CMAKE_C_FLAGS=flags,
                  CMAKE_CXX_FLAGS="-O2 -ffp-contract=off", BUILD_TESTING="ON",
                  ONH_KIT_ONLY="ON", ONH_LAB=roots["lab"], PCRECOMP=roots["pcrecomp"],
                  BLAST_DIR=roots["blast"], SMACK_SOURCE=roots["decoder"], SDL_PREFIX=sdl)
    env = dict(os.environ, PATH=str(cc) + os.pathsep + os.environ["PATH"])
    subprocess.run([args.cmake, "-G", "Ninja", "-S", assemble.ROOT, "-B", directory,
                    *(f"-D{name}={v.as_posix() if isinstance(v, Path) else v}" for name, v in config.items())],
                   env=env, cwd=work, check=True, timeout=300)
    subprocess.run([args.ninja, "-C", directory, "-j1", "onh_kit_inputs"],
                   env=env, cwd=work, check=True, timeout=1800)
    assemble.assemble(argparse.Namespace(**roots, out=kit, build=directory, csc=csc,
                                        ar=cc / "llvm-ar.exe", inputs=[work / "cache", *args.inputs], zip=True))


def executable(s):
    value = shutil.which(s)
    if not value:
        raise argparse.ArgumentTypeError(f"Supply a path to {s}.")
    return Path(value).resolve()


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("workspace", type=Path, help="a new, short external path")
    parser.add_argument("--download", action="store_true", help="fetch missing pinned build inputs")
    parser.add_argument("--inputs", type=Path, nargs="+", default=[], help="local archives and notices")
    parser.add_argument("--cmake", type=executable, default="cmake")
    parser.add_argument("--ninja", type=executable, default="ninja")
    for key in LOCK["repositories"]:
        parser.add_argument("--" + key, type=Path, help=f"local {key} source directory")
    return parser.parse_args()


if __name__ == "__main__":
    build(arguments())
