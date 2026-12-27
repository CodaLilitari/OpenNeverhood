# Restoring the local sound library

With the [Windows kit](windows.md#build-only-the-hd-packs-you-want), choose **Make HD packs** and select **Sound**. The launcher imports the audio from your copy and runs the restoration, audit and mixer checks below. Its [sound recipe](../packs/sound.json) lists the expected recording IDs, sample rates, lengths and hashes. The [download list](../setup/components.json) pins the software and model separately.

The HD player can use a private `sound.onh` alongside the [graphics and movies](restoration.md). All preparation is offline once you have the software and model. Playback uses your original game files and the finished pack. The model and restoration tools are only used during preparation. Keep your recordings, listening page, decoded files, model files and pack outside all source trees.

## Playback

Run `OpenNeverhood retail user HD` with the generated file at `HD/sound.onh`. To compare the HD picture with the original sound, set `ONH_ORIGINAL_AUDIO=1` for one launch. Leave the variable unset to enable the pack. Running without the HD argument uses the original picture and audio.

The game still chooses the sound, playback position, pitch, loop, pan and volume. DirectSound uses the same buffers, locks, rates and cursors as before. A host buffer keeps the additional samples corresponding to each verified write. Duplicated buffers share that data. The 44.1 kHz mixer selects the appropriate sample from the current fractional position. The separate movie stream uses the original file offset to distinguish films with identical openings. Original AVI soundtracks remain available for playback outside the game.

Each recording has an ID, sample rate and SHA-256 digests for the source, master and game copy. The pack builder verifies the ID and source rate as well as both PCM digests. This matters because some IDs have identical samples.

A short index finds candidate positions. The player checks the underlying PCM and the CRC of every affected block before using replacement samples. It plays the original wherever a match is unavailable. The index and CRCs help detect accidental corruption. Use only packs you generated from your own data.

Matching, disk reads and integrity checks run on the writing thread outside the mixer lock. A short copy publishes the verified samples. When the mixer actually uses restored audio, it also checks for combined peaks. It adjusts both channels together, looks ahead only within the existing audio block and releases gain over approximately 40 ms. This adds no delay to the game clock. It limits sample peaks to about −0.3 dBFS. Inter-sample peaks can be higher. The original-audio switch bypasses both changes.

Set `ONH_TRACE_SOUND=1` to log first uses and nonzero samples that could not be matched. The counts describe decoded data and mixer activity. They cannot establish what reached the speakers.

## Source inventory

On the tested September 1996 US edition the export contains the following mono recordings. Times are rounded and include aliases with identical decoded audio under separate IDs.

| Prefix | Contents | IDs | Source rate | Duration |
| --- | --- | ---: | --- | ---: |
| S | Effects and voices | 295 | 22,050 Hz | 402.5 s |
| M | Music | 34 | 22,050 Hz | 1,896.3 s |
| V | Smacker audio | 103 | 90 at 22,050 Hz and 13 at 11,025 Hz | 3,005.7 s |

There are 432 IDs and 420 distinct decoded recordings within the three groups. Another 448 films have no soundtrack. They stay silent. The exported PCM is little-endian signed 16-bit. The [bank reader](../src/archive.cpp) handles raw samples and signed byte differences with the shift recorded in the bank. The [ScummVM format implementation](https://github.com/scummvm/scummvm/blob/598c2b575a5cc59b7c4f8c729bbf919af6dcec38/engines/neverhood/sound.cpp#L505-L546) was a helpful reference.

## Prepare and compare

Use the external build and workspace in [the build guide](build.md). The commands below assume `src` points at this source tree and `build` at your build directory. Use Python with NumPy, SciPy, SoundFile and python-soxr. The export requires FFmpeg with Smacker support. Reserve about 3 GiB for the private sound files including validation, comparisons and temporary pack replacement. Model weights and Python packages need additional space.

```sh
export PYTHONDONTWRITEBYTECODE=1
"$build/onh_assets" retail --sound originals
python "$src/tools/sound_sources.py" retail originals --movie-receipts HD/movies
```

Use a new export directory. Omit `--movie-receipts HD/movies` if you have not prepared the movies. With it, the tool requires the compressed movie and decoded audio to agree with each prior receipt. This step writes `originals/sources.json`.

For a model-free conversion, run `python "$src/tools/sounds.py" originals restored --mode resample`. Use that mode for the verification step too. Choose a different output directory for each recipe.

For high-frequency restoration, prepare [FlashSR's inference source](https://github.com/jakeoneijk/FlashSR_Inference/tree/2292814a7ef74f61a5479c8d96e653d2f90f369d) as a separate directory named `FlashSR`. Use the source including `TorchJaekwon`, with its Python dependencies and an appropriate PyTorch build. No example recordings are used. Put the [three pinned model files](https://huggingface.co/datasets/jakeoneijk/FlashSR_weights/tree/5701dea5f6a45ed964f5cb5b9280b3a1f9b39882) in `weights`. [The loader](../tools/sound_model.py) checks each digest before loading. Third-party code and weights are separate from this project's license.

```sh
python "$src/tools/sounds.py" originals restored --tree FlashSR --weights weights \
    --trials 3 --mode adaptive --vram-limit 7170
python "$src/tools/sounds.py" originals restored --trials 3 --mode adaptive --check
python "$src/tests/sound_audit.py" originals restored audit.json
python "$src/tools/sound_pack.py" originals restored HD/sound.onh
"$build/onh_sound_test" HD/sound.onh
python "$src/tools/sound_compare.py" originals restored Sound.html --first S-68895082
```

Use one process. The reference run used CUDA. The allocator limit is in MiB and does not account for every driver allocation. To test a few sounds first add `--only S-68895082 S-44045140` to the inference step. Repeat without `--only` for the full library. It verifies earlier receipts before skipping completed tracks. Different models, recipes or edited files need a new directory. `--check` reads the outputs without running the model. The audit reopens both exports, including the quantized mixer samples. Choose new names for the audit report and listening page.

Open `Sound.html` locally. Press **A** to hear the original and **B** to hear the 48 kHz master. The player keeps position and level when switching. Filtering by resource ID and looping work offline. Keep the listening page and the two sound directories in their relative locations.

## What changes

* The [signal path](../tools/sound_dsp.py) starts with band-limited conversion. The low-rate 8-bit films also receive a zero-phase 16 Hz high-pass to reduce a strong DC offset. Mono stays mono.
* FlashSR estimates high frequencies in overlapping 5.12-second windows. In the three-trial recipe the shape of the added energy must follow the source high band. Music uses a 10 kHz lower limit and a smaller gain budget. Short or silent recordings use high-quality resampling only. Quiet windows and poor matches can omit the additional layer.
* The 48 kHz, 24-bit WAV is the listening master. The 44.1 kHz, 16-bit game copy has exactly two or four samples per original frame, including loop boundaries. Leaders, tails and long digital pauses are checked for silence. The peak processor targets −0.36 dB on a four-times oversampled grid. The verification ceiling leaves margin for quantization.
* The level check uses K weighting at 48 kHz and a whole-clip estimate below 400 ms. Its reference is the converted original after any DC correction. The audit checks the exported master and the game copy against that reference. The limits are a 1 LU change and −0.3 dBTP. These are individual recordings. Test overlapping effects, music and movie audio separately in the running player.
* The extra high frequencies are estimates. Use the A/B comparison to judge attacks, sibilants and hiss. The original files remain untouched.
