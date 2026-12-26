# Local HD pack

Keep your original media and the generated pack private. The scripts read the files imported by the [lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab). They do not run the installer, write to the disc image, alter a bank, synthesize audio or interpolate animation frames.

## Setup

Build [the native tools](build.md) including `onh_assets`. Use Python 3.11 or later in an external environment with PyTorch, NumPy and OpenCV. The reference run used PyTorch 2.9.1 with CUDA 12.8. Use a torch build suitable for your own device. Install OpenCV with FFmpeg support for Smacker decoding, plus `ffmpeg` and `ffprobe` on PATH. Reserve at least 23 GiB for the derived media and working space in addition to the game, dependencies and build. This estimate applies to the tested US release.

Download the two general compact models from [xinntao's Real-ESRGAN release](https://github.com/xinntao/Real-ESRGAN/releases/tag/v0.2.5.0). The loader verifies the exact files against the SHA-256 digests in [restoration.py](../tools/restoration.py) before loading weights. From the external workspace run the following.

```sh
export PYTHONDONTWRITEBYTECODE=1
mkdir -p models
url=https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0
for name in realesr-general-x4v3 realesr-general-wdn-x4v3
do
  curl -fLsS "$url/$name.pth" -o "models/$name.pth"
done
src="$PWD/OpenNeverhood"
core/onh_assets retail HD/graphics
python "$src/tools/placements.py" HD/graphics
python "$src/tools/graphics.py" HD/graphics models --only I-4086520E
python "$src/tools/movies.py" retail models HD/movies --only 04180001
```

The two short jobs test a room background and a clip. To use CPU inference add `--device cpu` to each model invocation. The CPU path uses float32, CUDA uses float16. Do not assume byte-identical images across devices. On machines with limited VRAM run the movie tool with `--batch 1`. The default batch size is four. Use `--ffmpeg` and `--ffprobe` to select specific executables.

## Finish and verify

```sh
python "$src/tools/graphics.py" HD/graphics models
python "$src/tools/movies.py" retail models HD/movies
python "$src/tools/graphics.py" HD/graphics models --check
python "$src/tools/movies.py" retail models HD/movies --check
native/OpenNeverhood retail user HD
```

Use a fresh export folder for `onh_assets` and only generate the placement index once. Both model scripts resume completed work after checking source and output digests. For a partial output or changed profile they stop, preserving the previous data. Use a new location for a different profile. The `--check` commands compare existing media to their source and receipts without new inference.

## What the player reads

* The graphics export keeps sprite offsets, frame durations, events, raw indices and coverage. The model runs at 4×, then the graphics path area-averages to 2×. Nearest opaque colours extend behind transparency during inference. Coverage comes from the source mask. A PNG's hidden RGB values are irrelevant to its silhouette.
* Some images borrow a scene palette. For those, an artificial label palette estimates edge weights only. Each `.idx` sample is four bytes containing the original palette index, an adjacent index, an 8-bit blend weight up to 128, and alpha. The actual colours come from the running game. The artificial label colours are never displayed.
* `placements.bin` indexes high-variation eight-pixel spans in active images. The renderer checks the position, orientation, sampled pixels and final pixel index against the original frame. It leaves unmatched or occluded pixels intact. Low-detail art, overlays, some effects and very small images can retain the original resolution. This is a heuristic. The number of files generated is not a count of verified replacements on screen.
* Each video is a 4× MJPEG AVI with 4:4:4 sampling and quality 95. The two general models are blended at 40% general and 60% weak-denoise weights. The original cadence and decoded audio are preserved. Creation checks frame counts, dimensions, time base, stream counts and decoded PCM hashes. In the game, the original decoder provides timing, sound and frame identity. The presenter seeks to the corresponding JPEG and uses matching source pixels to retain overlays. Missing files fall back to the original stream.

Restoration estimates details. It cannot establish what was present before the original capture and compression. Use the original presentation to compare text, clay surfaces, colour changes and motion.
