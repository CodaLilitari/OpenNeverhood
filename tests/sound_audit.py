"""Measure the private WAV and mixer files after quantization. CPU only."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys

import numpy as np
import soundfile as sf
from scipy import signal

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from movies import check_output, digest
from job_control import checkpoint
from sound_dsp import (MASTER, PLAY, db, exact_resample, oversampled_peaks, preserve_edges,
                       quiet_ranges, rms, source_base, weighted_level)


def peak(x, rate):
    return db(max(float(oversampled_peaks(x, rate).max()), float(np.abs(x).max())))


def remaining(x, wet, rate):
    """Residual below the band being restored, including peak correction."""
    low = signal.butter(8, 3000 if rate == 11025 else 5000, fs=MASTER, output="sos")
    v = signal.sosfilt(low, wet - x)
    return db(rms(v) / max(1e-10, rms(x)))


def measure(key, row, originals, restored):
    wav = restored / "masters" / (key + ".wav")
    data = originals / (key + ".pcm")
    mix = restored / (key + ".pcm")
    meta = json.loads((restored / (key + ".json")).read_text("ascii"))
    r, n = row["rate"], row["frames"]
    frames = round(n * MASTER / r)
    if (r not in (11025, 22050) or n <= 0 or data.stat().st_size != 2*n
            or digest(data) != row["sha256"] or meta["source"] != row["sha256"]
            or meta["name"] != key or meta["rate"] != r or meta["master"] != digest(wav)
            or meta["playback"] != digest(mix)):
        raise ValueError(f"Changed file or ID for {key}")
    info = sf.info(wav)
    if (info.subtype != "PCM_24" or info.samplerate != MASTER or info.channels != 1
            or info.frames != frames or mix.stat().st_size != n*(PLAY//r)*2):
        raise ValueError(f"Invalid length or format for {key}")
    x = np.fromfile(data, "<i2").astype(np.float32) / 32768
    y = sf.read(wav, dtype="float32")[0]
    z = np.fromfile(mix, "<i2").astype(np.float32) / 32768
    gaps = quiet_ranges(x)
    for a, b in gaps:
        if np.any(y[round(a*MASTER/r):round(b*MASTER/r)]) or np.any(z[a*(PLAY//r):b*(PLAY//r)]):
            raise ValueError(f"Nonzero pause in {key} at {a}")
    if any(not np.isfinite(v).all() for v in (x, y, z)):
        raise ValueError(f"Nonfinite sample in {key}")
    ref = source_base(x, r)
    preserve_edges(ref, x, r, MASTER, gaps)
    l0 = weighted_level(ref)
    a, b = peak(y, MASTER), peak(z, PLAY)
    lm = weighted_level(y) - l0
    mix48 = exact_resample(z, PLAY, MASTER, frames)
    lp = weighted_level(mix48) - l0
    result = dict(rate=r, mode=meta["mode"], source_frames=n, playback_frames=len(z),
                  master_frames=frames, gaps=len(gaps), zero_frames=sum(j-i for i, j in gaps),
                  master_peak=a, play_peak=b, master_lu=lm, play_lu=lp, dc_in=float(x.mean()),
                  dc_out=float(z.mean()), residual_db=db(rms(y-ref)/max(1e-9, rms(ref))),
                  low_residual_db=remaining(ref, y, r), start_error=float(z[0]-x[0]),
                  end_error=float(z[-1]-x[-1]), peak_control_cells=meta["limited_ms"],
                  windows=dict(Counter(w["mode"] for w in meta["windows"])))
    result["ok"] = (abs(lm) <= 1 and abs(lp) <= 1 and max(a, b) <= -.3
                    and abs(meta["loudness_delta"]-lm) <= .01)
    return result


def summarize(records):
    return dict(tracks=len(records), failed=[k for k, v in records.items() if not v["ok"]],
                duration=sum(v["source_frames"]/v["rate"] for v in records.values()),
                playback_frames=sum(v["playback_frames"] for v in records.values()),
                master_frames=sum(v["master_frames"] for v in records.values()),
                protected_gaps=sum(v["gaps"] for v in records.values()),
                protected_frames=sum(v["zero_frames"] for v in records.values()),
                modes=dict(Counter(v["mode"] for v in records.values())),
                worst_peak=max(max(v["master_peak"], v["play_peak"]) for v in records.values()),
                max_abs_master_lu=max(abs(v["master_lu"]) for v in records.values()),
                max_abs_play_lu=max(abs(v["play_lu"]) for v in records.values()))


def audit(args):
    out = args.report
    if out.exists() or out.is_symlink() or out.suffix.lower() != ".json":
        raise ValueError("Choose a new JSON file")
    check_output(out.resolve().parent)
    rows = json.loads((args.source / "sources.json").read_text("utf8"))
    results = {}
    for i, (key, row) in enumerate(sorted(rows.items()), 1):
        checkpoint(i, len(rows))
        if not re.fullmatch(r"[SMV]-[0-9A-F]{8}", key):
            raise ValueError("Invalid recording name")
        if args.kind and key[0] != args.kind:
            continue
        record = measure(key, row, args.source, args.restored)
        results[key] = record
        if not record["ok"]:
            print("CHECK", key, record)
        elif len(results) % 25 == 0:
            print(len(results), key, flush=True)
    if not results:
        raise ValueError("No matching sounds")
    summary = summarize(results)
    with out.open("x", encoding="utf8") as f:
        json.dump(dict(summary=summary, tracks=results), f, indent=2, allow_nan=False)
        f.write("\n")
    print(json.dumps(summary, indent=2))
    return int(bool(summary["failed"]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("restored", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--kind", choices=["S", "M", "V"])
    sys.exit(audit(parser.parse_args()))
