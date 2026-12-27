"""Restore the owner's original BLB movies as random-access MJPEG/PCM movies."""
import argparse
from fractions import Fraction
import hashlib
import json
from pathlib import Path
from job_control import checkpoint
import shutil
import struct
import subprocess as sp
import tempfile
import time

PROFILE = "general-v3-0.40-4x-mjpeg444-q95-v1"


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def check_output(folder):
    for path in (folder, *folder.parents):
        if (path / ".git").exists():
            raise ValueError("Keep media outside every source tree")
    folder.mkdir(parents=True, exist_ok=True)


def movies(root):
    for name in ("C", "HD", "M", "T"):
        bank = root / f"{name}.BLB"
        with bank.open("rb") as stream:
            magic, version, _, length, count = struct.unpack("<IHHII", stream.read(16))
            if (magic, version, length) != (0x02004940, 7, bank.stat().st_size) or count > 65535:
                raise ValueError(f"Invalid bank {bank.name}")
            keys = struct.unpack(f"<{count}I", stream.read(4 * count))
            for name_id in keys:
                kind, mode, _, _, offset, packed, size = struct.unpack("<BBHIIII", stream.read(20))
                if kind != 10:
                    continue
                if mode != 1 or packed != size or packed < 104 or offset + packed > length:
                    raise ValueError(f"Unexpected movie data in {bank.name}")
                yield f"{name_id:08X}", bank, offset, packed


def probe(program, path):
    out = sp.check_output([program, "-loglevel", "error", "-count_packets", "-show_entries",
                           "stream=codec_name,codec_type,width,height,nb_read_packets,r_frame_rate,"
                           "avg_frame_rate,sample_rate,channels,time_base", "-of", "json", path],
                          timeout=150, stdin=sp.DEVNULL)
    streams = json.loads(out)["streams"]
    return (next(s for s in streams if s["codec_type"] == "video"),
            [s for s in streams if s["codec_type"] == "audio"])


def audio_hash(program, path):
    # FFmpeg versions print different streamhash headers. Hash the same
    # decoded bytes as sound_sources.py, retaining the old receipt format.
    pcm = sp.check_output([program, "-v", "error", "-xerror", "-nostdin", "-threads", "1",
                           "-i", path, "-vn", "-map", "0:a:0", "-c:a", "pcm_s16le",
                           "-f", "s16le", "pipe:1"], timeout=120, stdin=sp.DEVNULL)
    if not pcm or len(pcm) % 2:
        raise ValueError("Invalid decoded movie audio")
    return "0,a,SHA256=" + hashlib.sha256(pcm).hexdigest()


def inspect(args, src, dst):
    original, audio = probe(args.ffprobe, src)
    video, restored_audio = probe(args.ffprobe, dst)
    rate = Fraction(original["r_frame_rate"])
    n = int(original["nb_read_packets"])
    if video["codec_name"] != "mjpeg" or int(video["nb_read_packets"]) != n:
        raise ValueError("Output frame count or codec differs")
    if (video["width"], video["height"]) != (4 * original["width"], 4 * original["height"]):
        raise ValueError("Unexpected movie dimensions")
    if Fraction(video["avg_frame_rate"]) != rate or Fraction(video["time_base"]) != 1/rate:
        raise ValueError(f'Frame rate changed from {rate} to {video["avg_frame_rate"]}')
    if len(audio) > 1 or len(audio) != len(restored_audio):
        raise ValueError("Audio track count changed")
    audio_id = None
    if audio:
        audio_id = audio_hash(args.ffmpeg, src)
        if not audio_id or audio_hash(args.ffmpeg, dst) != audio_id:
            raise ValueError("PCM comparison failed")
    return dict(frames=n, width=video["width"], height=video["height"], fps=str(rate),
                audio_streams=len(audio), audio_pcm_sha256=audio_id)


def render(args, model, src, dst):
    import cv2
    import numpy as np

    with src.open("rb") as stream:
        header = stream.read(104)
    mark, width, height, count, delay, flags = struct.unpack_from("<4sIIIiI", header)
    if mark != b"SMK2" or not 0 < count <= 20000 or not delay or flags != 0:
        raise ValueError("Expected a non-interlaced SMK2 file with a known rate")
    rate = Fraction(100000 if delay < 0 else 1000, abs(delay))
    capture = cv2.VideoCapture(str(src), cv2.CAP_FFMPEG)
    if not capture.isOpened():
        raise RuntimeError("OpenCV needs its FFmpeg backend with Smacker decoding")
    jpeg = [cv2.IMWRITE_JPEG_QUALITY, 95,
            cv2.IMWRITE_JPEG_SAMPLING_FACTOR, cv2.IMWRITE_JPEG_SAMPLING_FACTOR_444]
    command = [args.ffmpeg, "-v", "error", "-xerror", "-nostdin", "-n", "-threads", "1",
               "-f", "image2pipe", "-c:v", "mjpeg", "-framerate", str(rate), "-i", "pipe:0", "-threads", "1",
               "-i", src, "-map", "0:v:0", "-map", "1:a?", "-map_metadata", "-1",
               "-c:v", "copy", "-r:v", str(rate), "-c:a", "pcm_s16le", "-f", "avi", dst]
    with sp.Popen(command, stdin=sp.PIPE, stdout=sp.DEVNULL) as mux:
        try:
            for first in range(0, count, args.batch):
                images = []
                for _ in range(min(args.batch, count - first)):
                    valid, image = capture.read()
                    if not valid or image.shape != (height, width, 3):
                        raise ValueError("Smacker input ended early")
                    images.append(cv2.cvtColor(image, cv2.COLOR_BGR2RGB))
                for rgb in model(np.stack(images)):
                    ok, encoded = cv2.imencode(".jpg", cv2.cvtColor(rgb, cv2.COLOR_RGB2BGR), jpeg)
                    if not ok:
                        raise ValueError("JPEG encoding failed")
                    mux.stdin.write(encoded)
            if capture.read()[0]:
                raise ValueError("Unexpected extra input frame")
            mux.stdin.close()
            if mux.wait(timeout=100):
                raise ValueError("Movie mux failed")
        finally:
            capture.release()
            if mux.poll() is None:
                mux.kill()


def process(args):
    import cv2

    cv2.setNumThreads(1)
    check_output(args.output)
    inventory = sorted(movies(args.banks))
    if len(set(i[0] for i in inventory)) != len(inventory):
        raise ValueError("Ambiguous movie identifiers")
    if args.only:
        inventory = [i for i in inventory if i[0] in args.only]
        if len(inventory) != len(set(args.only)):
            raise ValueError("Unknown selection")
    model = None
    start = time.monotonic()
    total = 0
    for idx, (key, bank, offset, size) in enumerate(inventory, start=1):
        checkpoint(idx, len(inventory))
        result = args.output / (key + ".avi")
        manifest = args.output / (key + ".json")
        with bank.open("rb") as stream:
            stream.seek(offset)
            payload = stream.read(size)
        source_id = hashlib.sha256(payload).hexdigest()
        if manifest.is_file() and result.is_file():
            meta = json.loads(manifest.read_text(encoding="utf-8"))
            if (meta["profile"] != PROFILE or meta["source"] != source_id
                    or meta["output"] != digest(result)):
                raise ValueError(f"Different or incomplete prior work at {key}, use another directory")
            total += meta["frames"]
            continue
        if args.check or result.exists() or manifest.exists():
            raise ValueError(f"Missing or incomplete result at {key}")
        reserve = 5 * 1024**3
        if args.only and len(payload) >= 16:
            w, h, frames = struct.unpack_from("<III", payload, 4)
            reserve = min(reserve, 1024**3 + w * h * 16 * frames * 4 + size)
        if shutil.disk_usage(args.output).free < reserve:
            raise RuntimeError("Insufficient free space for the movie export")
        if model is None:
            from restoration import Restore
            model = Restore(args.weights, device=args.device)
        with tempfile.TemporaryDirectory(prefix=key + "-", dir=args.output) as workspace:
            src = Path(workspace) / "input.smk"
            dst = Path(workspace) / "output.avi"
            src.write_bytes(payload)
            del payload
            render(args, model, src, dst)
            meta = inspect(args, src, dst)
            meta.update(key=key, bank=bank.name, source=source_id, output=digest(dst),
                        bytes=dst.stat().st_size, profile=PROFILE)
            note = Path(workspace) / "meta.json"
            note.write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
            dst.rename(result)
            note.rename(manifest)
        total += meta["frames"]
        print(f'{idx}/{len(inventory)} {key} {meta["frames"]} frames, {meta["audio_streams"]} audio, '
              f'{total} total, {time.monotonic()-start:.1f}s', flush=True)
    print(f"Checked {len(inventory)} movies and {total} frames", flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("banks", type=Path)
    p.add_argument("weights", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--ffmpeg", default="ffmpeg")
    p.add_argument("--ffprobe", default="ffprobe")
    p.add_argument("--device", choices=["cuda", "cpu"], default="cuda")
    p.add_argument("--batch", type=int, choices=range(1, 9), default=4)
    p.add_argument("--only", nargs="+", type=str.upper)
    p.add_argument("--check", action="store_true", help="Verify only, never render missing movies")
    options = p.parse_args()
    options.output = options.output.resolve()
    process(options)
