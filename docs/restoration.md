# Local HD pack

On Windows, the [launcher](windows.md#build-only-the-hd-packs-you-want) runs these tools for you. The public [recipes](../packs) contain the US edition digest, graphics metadata, movie identifiers and timing, and hashes for the original recordings. Writing the actual packs requires your files.

Keep your original media and the generated pack private. The scripts read the files imported by the [lab](https://github.com/CodaLilitari/neverhood-pcrecomp-lab). The picture tools preserve movie frame counts, timing and original PCM. For restored sound, see [the optional mixer pack](sound.md). Both workflows leave the banks and disc image untouched.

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
python "$src/tools/placements.py" HD/graphics --vertical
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

Use a fresh export folder for `onh_assets` and generate each placement index once, in the order shown. Both model scripts resume completed work after checking source and output digests. For a partial output or changed profile they stop, preserving the previous data. Use a new location for a different profile. The `--check` commands compare existing media to their source and receipts without new inference. The graphics check also decodes each PNG, checks opacity against the original mask and verifies that dynamic texture samples refer to neighbouring source indices.

## What the player reads

* The graphics export keeps sprite offsets, frame durations, events, raw indices and coverage. The model runs at 4×, then the graphics path area-averages to 2×. Nearest opaque colours extend behind transparency during inference. Coverage comes from the source mask. A PNG's hidden RGB values are irrelevant to its silhouette.
* Some images borrow a scene palette. For those, an artificial label palette estimates edge weights only. Each `.idx` sample is four bytes containing the original palette index, an adjacent index, an 8-bit blend weight up to 128, and alpha. The actual colours come from the running game. The artificial label colours are never displayed.
* `placements.bin` indexes high-variation eight-pixel spans in active images. The optional `vertical.bin` adds narrow images that have no horizontal match. The reference export has 7,669 images in the horizontal index and another 227 in the vertical index. Of the 296 other images, 20 are inactive resources and 276 have no suitable marker. The model still processes those images for inspection. The renderer checks the position, orientation, sampled pixels and final pixel index against the original frame. It ranks competing poses by visible agreement and checks the background before blending a cutout edge. Near placeholder green or magenta colours it defers to the live palette. It leaves unmatched or occluded pixels intact. Low-detail art, overlays, some effects and very small images can retain the original resolution. This is a heuristic. The number of files generated is not a count of verified replacements on screen.
* Each video is a 4× MJPEG AVI with 4:4:4 sampling and quality 95. The two general models are blended at 40% general and 60% weak-denoise weights. The original cadence and decoded audio are preserved. Creation checks frame counts, dimensions, time base, stream counts and decoded PCM hashes. In the game, the original decoder provides timing, source samples and frame identity. The optional mixer pack operates after decoding. The presenter seeks to the corresponding JPEG and uses matching source pixels to retain overlays. Large clips can span multiple OpenDML forms within the same AVI. Missing files fall back to the original stream.

Restoration estimates details. It cannot establish what was present before the original capture and compression. Use the original presentation to compare text, clay surfaces, colour changes and motion.


## Optional room colours

An image without its own palette can be rendered a second time using the colours of a full-screen background it actually shared. To make the same set of 238 variants across 54 rooms as the Windows launcher, run

```sh
python "$src/tools/room_colors.py" HD/graphics models --recipe "$src/packs/graphics.json"
python "$src/tools/room_colors.py" HD/graphics models --recipe "$src/packs/graphics.json" --check
```

You can also extend the set from your own playthrough. Record an HD run with `ONH_TRACE=1`, or use the logs from [the round-trip test](testing.md). Run these commands after quitting the player.

```sh
python "$src/tools/room_colors.py" HD/graphics models check-run/wake.log check-run/load.log --skip-opaque-zero
python "$src/tools/room_colors.py" HD/graphics models check-run/wake.log check-run/load.log --skip-opaque-zero --check
```

A pair needs at least two matching presentations. Current traces record `palette=<background>` on a texture that matches the active colours, and `palette=-` when it cannot use a room variant. The generator skips mismatches. Older traces without these fields use shared screen time alone. The tool writes a separate PNG and receipt to `HD/graphics/rooms/<background>/`. It keeps the regular `.idx` file. During play the PNG is eligible only under that background and only while every occupied palette slot agrees within four levels per colour channel. Fades and colour cycling can cause an immediate return to the live texture. Look for `[hd-color]` entries in a new trace to confirm use. The number of variants depends on the rooms and poses actually seen.

Some bitmaps contain a colour that the game hides at draw time even though the stored mask marks it as opaque. In the dynamite room, mixing that hidden green with its neighbour leaves a bright fringe. The live renderer checks that a neighbouring colour is still visible before blending it. Even when the palette agrees, the renderer uses the indexed texture immediately beside an opaque zero that the game hid, so the room PNG cannot reintroduce that colour at the edge. The optional `--skip-opaque-zero` flag keeps potential index-zero keys out of new room PNGs so those sprites can use this live path. Use the same flag when checking that run. It leaves existing PNGs untouched. Omit the flag to include every observed pair when validating an older pack.

## Final picture

OpenNeverhood identifies the room and visible sprites in the game's indexed image. A door can move behind a wall, leaving too little visible area to meet the usual match threshold. In this case a fixed-colour sprite needs at least two placement markers, at least 64 visible pixels, a quarter of its sampled area and no more than one conflict per 32 confirmed foreground pixels. The presenter paints only matching pixels. Where the wall clips an opaque layer, its colour can soften the inside edge. Other occluders stay in front. The original hit regions and mouse coordinates remain at 640 × 480.

The game draws the cursor as a single tile from its current indexed sheet. The presenter looks for two distinctive runs of pixels, checks every visible nonzero pixel against that tile and smooths the inside of the matching silhouette. It keeps the live palette, mouse position and original hit region. When a match fails, the cursor keeps its original appearance. Set `ONH_ORIGINAL_POINTER=1` to compare it with the unfiltered cursor.

For a developer build, `ONH_ORIGINAL_GRAPHICS=1` and `ONH_ORIGINAL_MOVIES=1` independently disable those parts. A sound pack on its own leaves the game on the original picture path.

The default HD mode resizes the finished 1280 × 960 picture once. It integrates coverage when shrinking and uses bounded cubic interpolation for larger displays. At 1280 × 960 the player passes the pixels through. The filtering path handles picture sizes from a third of the source up to 4096 × 3072. Other sizes, allocation failures, the other F12 modes and original play use PCRecomp scaling. For a direct comparison, set `ONH_CLASSIC_SCALE=1` before launch. Unset it to restore the default.

## Watch and compare locally

Use a fresh output path for each command. To open films in a player such as VLC, verify the pack with `movies.py --check` first, then run the catalogue tool.

```sh
python "$src/tools/catalog.py" HD Movies
python "$src/tools/gallery.py" HD/graphics Artwork.html
python "$src/tools/compare.py" Compare.html \
  --scene check-run/wake "First room" "Compare the outline against the clay." "Presentation 575" \
  --scene check-run/load "Five rings" "Compare the hanging rings and the shadow." "Presentation 844"
```

`Movies/all.xspf` is in bank and byte-offset order. The game chooses the actual narrative order. `longer.xspf` selects clips lasting at least 20 seconds. There is also one playlist per bank and a tab-separated inventory. Regenerate the catalogue in a fresh directory if the absolute paths change. Some films reveal story events.

`Artwork.html` browses the fixed-colour PNGs and the optional room variants. It loads only the selected item and its neighbours from disk. Search by ID or step through frames with the arrow keys. The checkerboard makes alpha edges easier to inspect. Images which still need the game palette have no standalone RGB rendering. Keep the page in its original location relative to the graphics folder.

`Compare.html` is self-contained. Each scene takes the path stem of an original and HD pair, a tab label, a caption and a detail line. In the example, `wake-source.ppm` and `wake.ppm` came from a single presentation. The tool packages the exact RGB pixels as PNGs. You can also use a pair of PNGs from the [playtest driver](playtesting.md). Send `original` and `grab` in HD without stepping between them. For files called `f0000804-source.png` and `f0000804.png` supply the stem `path/to/session/f0000804`. This mode needs Pillow and preserves the captured PNGs. If a complete PPM pair and PNG previews share a stem, the tool uses the raw PPM pair.

Drag the divider, use the arrow keys or choose a full view. The page contains private game images and the playlists contain local paths. Keep both outside Git.
