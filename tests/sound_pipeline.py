"""Round trip generated noise, aliases and silence through the private pack format."""
from argparse import ArgumentParser, Namespace
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from movies import check_output, digest
from sound_audit import audit
from sound_compare import generate
from sound_pack import build
from sounds import process


def exercise(verifier, work):
    check = unittest.TestCase()
    source, output, pack = work / "source", work / "restored", work / "HD" / "sound.onh"
    source.mkdir()
    rng = np.random.default_rng(2026)

    def noise(size):
        return rng.integers(-3000, 3001, size, dtype="<i2")

    effect = noise(3503)
    music = noise(17532)
    music[8700:10100] = 0
    video = noise(9085)
    video[:350] = 0
    cases = {"S-00000001": effect, "S-00000002": effect,
             "S-00000003": np.zeros(22, "<i2"), "M-00000004": music, "V-00000005": video}
    rows = {}
    for key, samples in cases.items():
        pcm = samples.tobytes()
        (source / (key + ".pcm")).write_bytes(pcm)
        rows[key] = dict(rate=11025 if key[0] == "V" else 22050, frames=len(samples),
                         sha256=hashlib.sha256(pcm).hexdigest())
    (source / "sources.json").write_text(json.dumps(rows), encoding="ascii")

    args = Namespace(source=source, destination=output, mode="resample", trials=1, only=None,
                     check=False)
    process(args)
    args.check = True
    process(args)
    alias = output / "S-00000002.json"
    receipt = alias.read_bytes()
    check.assertEqual(json.loads(receipt)["reused"], "S-00000001")
    report = work / "audit.json"
    check.assertEqual(audit(Namespace(source=source, restored=output, report=report, kind=None)), 0)
    results = json.loads(report.read_bytes())["summary"]
    check.assertEqual(results["tracks"], len(cases))
    check.assertGreaterEqual(results["protected_gaps"], 3)
    check.assertEqual(results["playback_frames"], sum(
        r["frames"] * (44100 // r["rate"]) for r in rows.values()))
    build(source, output, pack)
    before = digest(pack)
    subprocess.run([verifier, pack], cwd=work, check=True, timeout=30)
    generate(source, output, work / "Sound.html", first="V-00000005")

    # An alias has identical PCM and SHA-256 but a different lookup ID.
    alias.write_bytes((output / "S-00000001.json").read_bytes())
    with check.assertRaises(ValueError):
        build(source, output, pack)
    with check.assertRaises(ValueError):
        process(args)
    with check.assertRaises(ValueError):
        generate(source, output, work / "wrong.html")
    alias.write_bytes(receipt)
    (output / "M-00000004.pcm").write_bytes(bytes(4 * len(music)))
    with check.assertRaises(ValueError):
        build(source, output, pack)
    check.assertEqual(digest(pack), before)
    print("PASS synthetic source, restoration, audit, playback, listening page and stale files")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("verifier", type=Path, help="path to onh_sound_test")
    parser.add_argument("work", type=Path, help="existing or new directory outside source trees")
    settings = parser.parse_args()
    check_output(settings.work.resolve())
    with TemporaryDirectory(dir=settings.work.resolve()) as scratch:
        exercise(settings.verifier.resolve(strict=True), Path(scratch))
