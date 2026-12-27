"""Restore private 48 kHz masters and exact-duration mixer data, one recording at a time."""
import argparse
import hashlib
import json
import os
from pathlib import Path
from job_control import checkpoint
import re
import tempfile
import time

import numpy as np
import soundfile as sf

from movies import check_output, digest
from sound_dsp import encode, MASTER
from sound_model import Flash

REVISION = "onh-sound-v1"


def paths(folder, key):
    return folder / (key + ".pcm"), folder / "masters" / (key + ".wav"), folder / (key + ".json")


def verify(folder, key, row, recipe):
    playback, wav, sidecar = paths(folder, key)
    report = json.loads(sidecar.read_text("ascii"))
    info = sf.info(wav)
    expected = row["frames"] * (44100 // row["rate"])
    if (report.get("name") != key or report.get("rate") != row["rate"]
            or report["source"] != row["sha256"] or report["recipe"] != recipe
            or report["frames"] != expected or playback.stat().st_size != expected * 2
            or report["playback"] != digest(playback) or report["master"] != digest(wav)
            or info.frames != round(row["frames"] * MASTER / row["rate"])
            or info.samplerate != MASTER or info.channels != 1 or info.subtype != "PCM_24"
            or report["playback_dbtp"] > -.3 or report["master_dbtp"] > -.3
            or abs(report["loudness_delta"]) > 1):
        raise ValueError(f"Changed file or recipe for {key}. Use a new private output directory.")
    return report


def produce(source, destination, key, row, recipe, flash, reuse):
    playback, wav, sidecar = paths(destination, key)
    cached = reuse.get((row["sha256"], key[0], row["rate"]))
    with tempfile.TemporaryDirectory(dir=destination) as work:
        temp = Path(work)
        tp, tw = temp / playback.name, temp / wav.name
        if cached:
            p, w, data = paths(destination, cached)
            tp.write_bytes(p.read_bytes())
            tw.write_bytes(w.read_bytes())
            report = json.loads(data.read_text("ascii"))
            report["reused"] = cached
        else:
            raw = np.fromfile(source, dtype="<i2").astype(np.float32) / 32768
            seed = int(row["sha256"][:8], 16) & 0x7fffffff
            master, pcm, report = encode(raw, row["rate"], flash, seed, recipe["mode"],
                                         recipe["trials"], key[0] == "M")
            sf.write(tw, master, MASTER, format="WAV", subtype="PCM_24")
            pcm.tofile(tp)
            report.update(source=row["sha256"], recipe=recipe, master=digest(tw),
                          playback=digest(tp), seed=seed)
        receipt = temp / sidecar.name
        report["name"] = key
        receipt.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="ascii")
        for new, dest in ((tp, playback), (tw, wav), (receipt, sidecar)):
            if dest.exists():
                if digest(dest) != digest(new):
                    raise ValueError(f"Refusing to overwrite changed file {dest}")
            else:
                os.replace(new, dest)


def process(args):
    source, destination = args.source.resolve(), args.destination.resolve()
    if source == destination:
        raise ValueError("Choose separate source and output directories")
    check_output(destination)
    check_output(destination / "masters")
    inventory = json.loads((source / "sources.json").read_text("ascii"))
    keys = args.only or sorted(inventory, key=lambda k: ("SMV".index(k[0]), k))
    flash = None
    reuse = {}
    start = time.monotonic()
    code = b"".join(Path(__file__).with_name(name).read_bytes().replace(b"\r\n", b"\n")
                    for name in ("sound_dsp.py", "sound_model.py"))
    recipe = dict(version=REVISION, mode=args.mode, trials=args.trials,
                  algorithm=hashlib.sha256(code).hexdigest())
    for i, key in enumerate(keys, 1):
        checkpoint(i, len(keys))
        if not re.fullmatch(r"[SMV]-[0-9A-F]{8}", key):
            raise ValueError("Invalid track name")
        row = inventory[key]
        pcm = source / f"{key}.pcm"
        if (row["rate"] not in (11025, 22050) or pcm.stat().st_size != row["frames"]*2
                or digest(pcm) != row["sha256"]):
            raise ValueError(f"Unexpected source {key}")
        done = paths(destination, key)[2].exists()
        if not args.check and not done:
            if args.mode != "resample" and flash is None:
                if not (args.tree and args.weights):
                    raise ValueError("Supply the local FlashSR tree and weights")
                if args.device == "cuda" and args.vram_limit:
                    import torch
                    free, total = torch.cuda.mem_get_info()
                    if free < args.vram_limit * 2**20:
                        raise RuntimeError("Insufficient free VRAM for the requested budget")
                    torch.cuda.set_per_process_memory_fraction(min(1., args.vram_limit * 2**20 / total))
                flash = Flash(args.tree.resolve(), args.weights.resolve(), args.device)
            produce(pcm, destination, key, row, recipe, flash, reuse)
        report = verify(destination, key, row, recipe)
        reuse.setdefault((row["sha256"], key[0], row["rate"]), key)
        print(f"{i}/{len(keys)} {key} {'verified' if done else report['mode']} "
              f"{report['loudness_delta']:+.3f} LU  {report['playback_dbtp']:.2f} dBTP "
              f"{report['added_db']:.2f} dB added  {time.monotonic()-start:.1f} s", flush=True)
    print(f"{len(keys)} IDs verified, {len(reuse)} distinct recordings within categories")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--tree", type=Path)
    parser.add_argument("--weights", type=Path)
    parser.add_argument("--device", default="cuda")
    parser.add_argument("--vram-limit", type=int, help="maximum CUDA allocator size in MiB")
    parser.add_argument("--mode", choices=["adaptive", "fixed", "resample"], default="adaptive")
    parser.add_argument("--trials", type=int, choices=[1, 2, 3], default=1)
    parser.add_argument("--only", nargs="+")
    parser.add_argument("--check", action="store_true")
    process(parser.parse_args())
