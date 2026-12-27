"""Create a private offline A/B player for locally restored recordings."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import wave

import numpy as np
import soundfile as sf

from gallery import path_to
from movies import check_output, digest


def envelope(samples):
    # A shared linear scale for A and B; this never changes playback gain.
    x = np.frombuffer(samples, "<i2").astype(np.int32)
    width = max(1, len(x) // 288)
    cols = np.maximum.reduceat(np.abs(x), np.arange(0, len(x), width))
    return base64.b64encode(np.minimum(255, cols//128).astype("u1")).decode("ascii")


def generate(source, restored, output, first=None):
    source, restored, output = source.resolve(), restored.resolve(), output.resolve()
    if output.suffix.lower() != ".html" or output.exists():
        raise ValueError("Choose a new HTML file")
    original = source / "listen"
    check_output(output.parent)
    check_output(original)
    records = json.loads((source / "sources.json").read_text("utf8"))
    items = []
    for key, row in sorted(records.items(), key=lambda kv: ("SMV".index(kv[0][0]), kv[0])):
        if not re.fullmatch(r"[SMV]-[0-9A-F]{8}", key):
            raise ValueError("Invalid recording ID")
        rate = row["rate"]
        pcm = (source / f"{key}.pcm").read_bytes()
        preview = (restored / f"{key}.pcm").read_bytes()
        report = json.loads((restored / f"{key}.json").read_text("ascii"))
        if (report.get("name") != key or report.get("rate") != rate
                or hashlib.sha256(pcm).hexdigest() != row["sha256"] or row["sha256"] != report["source"]
                or hashlib.sha256(preview).hexdigest() != report["playback"]
                or digest(restored / "masters" / f"{key}.wav") != report["master"]):
            raise ValueError(f"Audio hash mismatch for {key}")
        path = original / (key + ".wav")
        if not path.exists():
            with path.open("xb") as f, wave.open(f, "wb") as wav:
                wav.setparams((1, 2, rate, 0, "NONE", "NONE"))
                wav.writeframes(pcm)
        with wave.open(str(path), "rb") as wav:
            if wav.getparams()[:4] != (1, 2, rate, row["frames"]) or wav.readframes(row["frames"]) != pcm:
                raise ValueError(f"Invalid listening copy for {key}")
        with sf.SoundFile(restored / "masters" / f"{key}.wav") as master:
            if (master.channels, master.samplerate, master.subtype, len(master)) != (
                    1, 48000, "PCM_24", report["master_frames"]):
                raise ValueError(f"Invalid master for {key}")
            bars = envelope(master.read(dtype="int16").astype("<i2", copy=False))
        items.append(dict(id=key, seconds=row["frames"]/rate, rate=rate, frames=row["frames"],
                          source=envelope(pcm), restored=bars, method=report["mode"],
                          delta=round(report["loudness_delta"], 3), peak=round(report["master_dbtp"], 2),
                          windows=len(report["windows"]), reused=report.get("reused")))
    if not items or (first and first not in records):
        raise ValueError("No matching starting track")
    cfg = dict(items=items, paths=[path_to(original, output), path_to(restored / "masters", output)],
               first=first or items[0]["id"])
    template = Path(__file__).with_name("sound.html.in").read_text("utf8")
    with output.open("x", encoding="utf8", newline="\n") as f:
        f.write(template.replace("__LIBRARY__", json.dumps(cfg, separators=(",", ":")).replace("<", "\\u003c")))
    print(f"{len(items)} paired recordings")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("restored", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--first")
    generate(**vars(parser.parse_args()))
