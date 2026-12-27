"""Index onh_assets --sound output and decode the disc's mono Smacker soundtracks."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess

from movies import check_output, digest, movies
from job_control import checkpoint


def make_inventory(args):
    out = args.directory.resolve()
    check_output(out)
    records = {}
    with (out / "sounds.tsv").open(encoding="ascii", newline="") as index:
        for row in csv.DictReader(index, delimiter="\t"):
            key = row["name"]
            if not re.fullmatch(r"[SM]-[A-F0-9]{8}", key) or key in records:
                raise ValueError(f"Bad sound name {key}")
            path = out / f"{key}.pcm"
            frames = int(row["frames"])
            if path.stat().st_size != 2 * frames or frames <= 0 or int(row["rate"]) != 22050:
                raise ValueError(f"Bad sound data {key}")
            records[key] = dict(rate=22050, frames=frames, bank=row["bank"],
                                shift=int(row["shift"]), sha256=digest(path))
    silent = 0
    clips = list(movies(args.game))
    for i, (key, bank, offset, size) in enumerate(clips, 1):
        checkpoint(i, len(clips))
        with bank.open("rb") as f:
            f.seek(offset)
            header = f.read(104)
            tracks = [t for t in struct.unpack_from("<7I", header, 72) if t & 0x40000000]
            if not tracks:
                silent += 1
                continue
            rate = tracks[0] & 0xFFFFFF
            if (len(tracks) != 1 or tracks[0] & 0x1C000000 or rate not in (11025, 22050)
                    or size > 128 * 1024 * 1024):
                raise ValueError(f"Unexpected Smacker audio format {key}")
            payload = header + f.read(size - len(header))
        name = "V-" + key
        if len(payload) != size or name in records:
            raise ValueError(f"Truncated or duplicate movie {key}")
        pcm = subprocess.check_output(
            [args.ffmpeg, "-v", "error", "-xerror", "-threads", "1", "-nostdin",
             "-i", "pipe:0", "-vn", "-map", "0:a", "-c:a", "pcm_s16le",
             "-f", "s16le", "pipe:1"], input=payload, timeout=120)
        pcm_hash = hashlib.sha256(pcm).hexdigest()
        movie_hash = hashlib.sha256(payload).hexdigest()
        if not pcm or len(pcm) % 2:
            raise ValueError(f"Bad PCM length {key}")
        if args.movie_receipts:
            receipt = json.loads((args.movie_receipts / f"{key}.json").read_text("utf8"))
            if (receipt["key"] != key or receipt["source"] != movie_hash
                    or receipt["audio_pcm_sha256"] != "0,a,SHA256=" + pcm_hash):
                raise ValueError(f"Mismatch with the movie restoration {key}")
        path = out / f"{name}.pcm"
        if path.exists():
            if digest(path) != pcm_hash:
                raise ValueError(f"Refusing to replace changed source {name}")
        else:
            with path.open("xb") as f:
                f.write(pcm)
        records[name] = dict(rate=rate, frames=len(pcm) // 2, bank=bank.name,
                             bits=16 if tracks[0] & 0x20000000 else 8,
                             movie=movie_hash, sha256=pcm_hash)
    print(f"{silent} silent movies left alone")
    for prefix in "SMV":
        group = [r for k, r in records.items() if k.startswith(prefix)]
        duration = sum(r["frames"] / r["rate"] for r in group)
        print(f"{prefix}  {len(group)} tracks  {duration:.3f} s")
    path = out / "sources.json"
    data = (json.dumps(records, indent=2, sort_keys=True) + "\n").encode("ascii")
    if not path.exists():
        with path.open("xb") as f:
            f.write(data)
    elif path.read_bytes() != data:
        raise ValueError("The existing source inventory differs. Use a fresh export.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("directory", type=Path, help="private onh_assets --sound export")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--movie-receipts", type=Path, help="cross-check movies.py PCM hashes")
    make_inventory(parser.parse_args())
