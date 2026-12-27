# HD pack recipes

To play, use [Windows setup](../docs/windows.md) or the [command-line tools](../docs/restoration.md). Copying these JSON files into the game's HD folder will not install a pack. They describe the original resources, how to process them and how to check the result. The media comes from your own disc.

## What's in each recipe

| Selection | Recipe input | Generated on your computer |
| --- | --- | --- |
| [Artwork](graphics.json) | The raster export and its index, plus a list of layer IDs for each of 54 room palettes | 7,111 fixed-colour textures, 1,081 dynamic textures and 238 room variants under `HD/graphics` |
| [Movies](movies.json) | 551 source clips identified by bank, resource ID and SHA-256 | One 4× AVI per clip under `HD/movies`, preserving 55,273 frames in total |
| [Sound](sound.json) | 432 decoded recordings with sample rates, lengths and PCM digests | `HD/sound.onh` for playback and separate 48 kHz masters in the local workshop |

You can make each pack independently. For example, Sound reads the 103 movie soundtracks directly from the original banks. You can keep the original video.

## How verification works

1. The launcher checks the program and all seven banks against the [supported edition](../setup/disc-us.json). Each recipe's `edition` is the SHA-256 of that file. An incomplete or mismatched installation stops before downloading the optional tools.
2. The [recipe runner](../setup/recipes.py) selects the requested packs and the [pinned dependencies](../setup/components.json). Each recipe uses a named profile implemented by the project's tools. The launcher stages work outside the active HD directory, checks the results and activates one finished pack at a time.
3. **Verify files** reads the installed media again and compares it with the local build record. Different processors can produce slightly different pixels or samples. The public hashes describe the inputs. Keep your generated files, build records and originals together on your own computer.

In the movie table, the width and height describe the **output**. Frame rates are fractions. In the sound table, the PCM digest covers the decoded mono signed 16-bit little-endian samples before restoration. `S` identifies effects and voices, `M` music and `V` movie audio. Some IDs share a recording. The mixer still needs their individual IDs.

See [the picture pipeline](../docs/restoration.md#what-the-player-reads), [the sound pipeline](../docs/sound.md#what-changes) and [test coverage](../docs/testing.md#windows-kit-results).
