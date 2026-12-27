"""Run one restoration tool in the kit's isolated Python."""
from __future__ import annotations

import json
from pathlib import Path
import runpy
import sys

TOOLS = ("placements", "graphics", "room_colors", "movies", "sound_sources", "sounds",
         "sound_audit", "sound_pack")


def main():
    name, env, *rest = sys.argv[1:]
    here = Path(__file__).resolve().parent
    folder = (here if (here / "tools").is_dir() else here.parent) / "tools"
    sys.path[:0] = [str(folder), *json.loads(env)]
    if name == "probe":
        import torch
        import numpy
        device, *parts = rest
        if device == "cuda" and not torch.cuda.is_available():
            raise SystemExit("CUDA is unavailable. Select CPU or check the NVIDIA driver.")
        if "movies" in parts or "graphics" in parts:
            import cv2
            if not cv2.videoio_registry.hasBackend(cv2.CAP_FFMPEG):
                raise SystemExit("OpenCV needs FFmpeg support.")
        if "sound" in parts:
            import soundfile
            import scipy
            import soxr
            from FlashSR.FlashSR import FlashSR
        print("Ready", torch.__version__, numpy.__version__, device, parts)
        return
    if name not in TOOLS:
        raise ValueError("Unknown restoration step.")
    tool = folder / (name + ".py")
    sys.argv[:] = [str(tool), *rest]
    runpy.run_path(str(tool), run_name="__main__")


if __name__ == "__main__":
    main()
