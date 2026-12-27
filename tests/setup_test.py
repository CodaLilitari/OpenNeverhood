"""Exercise the Windows installer protocol without a disc, a network or a compiler."""
from contextlib import redirect_stdout
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest.mock import Mock, patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "setup"))

import components
import first_run as setup
import recipes
from build_player import sha256


def fingerprint(data):
    return {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}


class Scratch(unittest.TestCase):
    def setUp(self):
        context = tempfile.TemporaryDirectory(prefix="onh-setup-")
        self.addCleanup(context.cleanup)
        self.base = Path(context.name).resolve()
        self.kit = self.base / "Application Ω"
        self.root = self.base / "Clay & Copper"
        self.kit.mkdir()
        self.root.mkdir()
        self.task = setup.Task(self.root, io.StringIO(), self.root / ".stop")
        log = redirect_stdout(io.StringIO())
        log.__enter__()
        self.addCleanup(log.__exit__, None, None, None)

    def swap(self, target, **kwargs):
        stop = patch.multiple(target, **kwargs)
        stop.start()
        self.addCleanup(stop.stop)


class Installer(Scratch):
    def setUp(self):
        super().setUp()
        self.disc = self.base / "Fake CD"
        self.disc.mkdir()
        (self.kit / "bin").mkdir()
        for name in setup.DLLS:
            (self.kit / "bin" / name).write_bytes(name.encode("ascii"))
        (self.kit / "components.json").write_text("{}", encoding="ascii")
        files = {x.relative_to(self.kit).as_posix(): sha256(x)
                 for x in self.kit.rglob("*") if x.is_file()}
        setup.write_record(self.kit / "kit.json", {"files": files})
        targets = {"SETUP/NHC.EXE": "NHC.EXE", "DATA/A.BLB": "A.BLB"}
        inputs = {}
        for rel, name in targets.items():
            src = self.disc / rel
            src.parent.mkdir()
            data = ("fixture " + name).encode("ascii")
            src.write_bytes(data)
            inputs[name] = fingerprint(data)
        # Neither the toolkit nor any original media is needed by CTest.
        fake = types.SimpleNamespace(TARGETS=targets, extract=Mock())
        importer = patch.dict(sys.modules, {"import_disc": fake})
        importer.start()
        self.addCleanup(importer.stop)
        self.swap(setup, APP=self.kit, FILES=inputs, INTRO=fingerprint(b"frame")["sha256"],
                  require_space=Mock(), build=self.compile)
        self.frame = b"frame"
        self.task.run = self.run_preview

    def compile(self, retail, scratch, exe, run, progress):
        setup.verify_retail(retail)
        exe.write_bytes(b"test player")

    def run_preview(self, args, cwd, timeout, extra):
        self.assertNotEqual(args[2], self.root / "Saves")
        self.assertEqual(extra["NH_HEADLESS"], "1")
        Path(extra["NH_CAPTURE"]).write_bytes(self.frame)

    def test_disc_folder_rebuild_and_rollback(self):
        self.task.install(self.disc / "DATA")
        first = self.task.active()
        saves = self.root / "Saves"
        saves.mkdir()
        sentinel = saves / "mine"
        sentinel.write_bytes(b"keep")
        self.frame = b"different"
        with self.assertRaisesRegex(ValueError, "opening frame"):
            self.task.install("")
        self.assertEqual(first, self.task.active())
        self.assertEqual(list(first.parent.iterdir()), [first])
        self.frame = b"frame"
        self.task.install("")
        self.assertNotEqual(first, self.task.active())
        self.assertTrue((first / "Player.exe").exists())
        self.assertEqual(sentinel.read_bytes(), b"keep")

    def test_wrong_edition_and_interruption(self):
        (self.disc / "DATA/A.BLB").write_bytes(b"fixture X.BLB")
        with self.assertRaisesRegex(ValueError, "differs"):
            self.task.install(self.disc)
        self.assertIsNone(setup.installed(self.root))
        self.task.stop.touch()
        with self.assertRaises(setup.Stopped):
            self.task.install(self.disc)
        self.assertFalse((self.root / "active.json").exists())

    def test_check_kit_and_originals_on_play(self):
        self.task.install(self.disc)
        folder = self.task.active()
        (folder / "retail/NHC.EXE").write_bytes(b"fixture BAD.EXE")
        with self.assertRaisesRegex(ValueError, "NHC.EXE"):
            self.task.play("hd")
        (self.kit / "components.json").write_text("[]", encoding="ascii")
        with self.assertRaisesRegex(ValueError, "components.json"):
            setup.checked_manifest()

    def test_image_types_and_sibling_cue(self):
        cue = self.base / "Game.cue"
        binfile = self.base / "Game One.BIN"
        binfile.touch()
        cue.write_text('REM single\nFILE "Game One.BIN" BINARY\n'
                       '  TRACK 01 MODE1/2352\n   INDEX 01 00:00:00\n', encoding="ascii")
        self.assertEqual(setup.cue_image(cue), binfile)
        with cue.open("a", encoding="ascii") as f:
            f.write("TRACK 02 AUDIO\n")
        with self.assertRaises(ValueError):
            setup.cue_image(cue)
        import import_disc
        for suffix in (".bin", ".ISO", ".zip"):
            selected = self.base / ("game" + suffix)
            selected.touch()
            import_disc.extract.side_effect = zipfile.BadZipFile("test failure")
            with self.assertRaisesRegex(ValueError, "Cannot import"):
                setup.import_original(selected, self.base / "into", self.task.progress)
            self.assertEqual(import_disc.extract.call_args.args[0], selected)

    def test_bad_receipt_and_external_library(self):
        setup.write_record(self.root / "active.json", {"copy": ".."})
        self.assertIsNone(setup.installed(self.root))
        self.assertEqual(setup.safe_dir(self.root), self.root)
        (self.root / ".git").write_text("worktree")
        with self.assertRaisesRegex(ValueError, "outside Git"):
            setup.safe_dir(self.root / "work")

    def test_no_uninstalled_media(self):
        self.task.install(self.disc)
        fake = Mock()
        fake.pid = 123
        fake.wait.return_value = 0
        for available, mode, disabled in (
                ({"sound"}, "hd", {"GRAPHICS", "MOVIES"}),
                ({"movies"}, "hd", {"GRAPHICS", "AUDIO"}),
                ({"graphics"}, "hd", {"MOVIES", "AUDIO"}),
                (set(recipes.KINDS), "picture", {"AUDIO"}),
                (set(recipes.KINDS), "hd", set())):
            with patch.object(recipes, "ready", return_value=available), \
                    patch.object(setup.subprocess, "Popen", return_value=fake) as start:
                self.task.play(mode)
                env = start.call_args.kwargs["env"]
                self.assertEqual({k for k in ("GRAPHICS", "MOVIES", "AUDIO")
                                  if "ONH_ORIGINAL_" + k in env}, disabled)


class Packs(Scratch):
    def test_public_recipes(self):
        self.assertEqual(len(setup.FILES), 8)
        art, clips, audio = (recipes.recipe(k) for k in recipes.KINDS)
        self.assertEqual(art["fixed"] + art["live"], 8192)
        self.assertEqual(sum(map(len, art["rooms"].values())), 238)
        self.assertEqual(len(clips["clips"]), 551)
        self.assertEqual(sum(v[4] for v in clips["clips"].values()), 55273)
        self.assertEqual(len(audio["recordings"]), 432)
        self.assertEqual(sum(v[-1] for v in clips["clips"].values()), audio["counts"]["V"])
        self.assertEqual(sum(audio["counts"].values()), 432)
        for k in recipes.KINDS:
            for device in ("cpu", "cuda"):
                items = list(components.sources({k}, device))
                for _, _, row in items:
                    self.assertTrue(row["url"].startswith("https://"))
                    self.assertRegex(row["sha256"], r"^[a-f0-9]{64}$")
                wheels = [x["group"] for kind, _, x in items if kind == "wheel"]
                self.assertEqual(wheels.count(device), 1)
                self.assertEqual("audio" in wheels, k == "sound")
                self.assertEqual("image" in wheels, k != "sound")

    def test_download_resumes_then_works_offline(self):
        payload = b"fixture data"
        spec = dict(fingerprint(payload), url="https://example.invalid/fixture")
        path = self.base / "tools.bin"
        (self.base / "tools.bin.part").write_bytes(payload[:3])
        stream = io.BytesIO(payload[3:])
        stream.status, stream.headers = 206, {"Content-Range": "bytes 3-11/12"}
        stream.geturl = lambda: spec["url"]
        with patch.object(components.urllib.request, "urlopen", return_value=stream) as get:
            components.fetch(self.task, path, spec, lambda n: None)
            self.assertEqual(get.call_args.args[0].get_header("Range"), "bytes=3-")
            self.assertEqual(path.read_bytes(), payload)
            components.fetch(self.task, path, spec, lambda n: None)
            get.assert_called_once()
        path.write_bytes(b"other")
        with self.assertRaisesRegex(ValueError, "Different file"):
            components.fetch(self.task, path, spec, lambda n: None)
        self.assertEqual(path.read_bytes(), b"other")

    def test_no_download_before_originals(self):
        with patch.object(recipes, "prepare") as start, self.assertRaisesRegex(ValueError, "missing"):
            recipes.restore(self.task, self.base / "absent", {"graphics"}, "cpu")
        start.assert_not_called()
        self.assertFalse((self.root / "Workshop").exists())

    def test_atomic_activation_and_verify(self):
        output = self.root / "Workshop/making/sound/sound.onh"

        def generate(folder, rules):
            self.assertEqual(rules["title"], "Soundstage")
            folder.mkdir(exist_ok=True)
            output.write_bytes(b"checked")
            return output

        workshop = Mock()
        workshop.return_value.sound.side_effect = generate
        self.swap(recipes, Workshop=workshop, verify_retail=Mock())

        def restore():
            recipes.restore(self.task, self.base / "fixture", {"sound"}, "cpu")

        with patch.object(recipes, "write_record", side_effect=OSError("full")):
            with self.assertRaises(OSError):
                restore()
        self.assertEqual(recipes.ready(self.root), set())
        self.assertTrue(output.is_file())
        restore()
        self.assertEqual(recipes.ready(self.root), {"sound"})
        self.assertFalse(output.exists())
        restore()
        self.assertEqual(workshop.call_count, 2)
        recipes.verify_packs(self.task)
        (self.root / "HD/sound.onh").write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "changed"):
            recipes.verify_packs(self.task)
        (self.root / "HD/sound.onh").unlink()
        with self.assertRaisesRegex(ValueError, "incomplete"):
            recipes.verify_packs(self.task)

    def test_sound_matches_the_disc_movie_inventory(self):
        videos = recipes.recipe("movies")["clips"]
        audio = recipes.recipe("sound")
        records = audio["recordings"]
        soundtrack_ids = {key for key in records if key.startswith("V-")}
        self.assertEqual(soundtrack_ids, {"V-" + key for key, row in videos.items() if row[-1]})
        self.assertEqual(len({row[-1] for row in records.values()}), 420)
        for group, expected in audio["counts"].items():
            self.assertEqual(sum(k.startswith(group + "-") for k in records), expected)
        for rate, frames, digest in records.values():
            self.assertIn(rate, (11025, 22050))
            self.assertGreater(frames, 0)
            self.assertRegex(digest, r"^[a-f0-9]{64}$")

    def test_resume_checks_originals_and_keeps_finished_packs(self):
        def movies(folder, rules):
            folder.mkdir()
            (folder / "04180001.avi").write_bytes(b"checked clip")
            return folder

        def sound(folder, rules):
            folder.mkdir(exist_ok=True)
            target = folder / "sound.onh"
            target.write_bytes(b"checked recording")
            return target

        workshop = Mock()
        worker = workshop.return_value
        worker.movies.side_effect = movies
        worker.sound.side_effect = setup.Stopped()
        verify = Mock()
        self.swap(recipes, Workshop=workshop, verify_retail=verify,
                  pack_digest=Mock(return_value="a" * 64))
        parts = {"movies", "sound"}

        def restore():
            recipes.restore(self.task, self.kit, parts, "cpu")

        with self.assertRaises(setup.Stopped):
            restore()
        self.assertEqual(recipes.ready(self.root), {"movies"})
        receipt = self.root / "HD/installed.json"
        previous = receipt.read_bytes()
        verify.side_effect = ValueError("Missing bank")
        with self.assertRaisesRegex(ValueError, "Missing bank"):
            restore()
        self.assertEqual(receipt.read_bytes(), previous)
        self.assertEqual(workshop.call_count, 1)
        verify.side_effect = None
        worker.sound.side_effect = sound
        restore()
        self.assertEqual(recipes.ready(self.root), parts)
        self.assertEqual(workshop.call_args.args[3], {"sound"})
        self.assertEqual(worker.movies.call_count, 1)
        self.assertEqual(verify.call_count, 3)
        self.assertEqual((self.root / "HD/movies/04180001.avi").read_bytes(), b"checked clip")

    def test_unrecognized_pack_is_preserved(self):
        self.swap(recipes, verify_retail=Mock())
        target = self.root / "HD/sound.onh"
        target.parent.mkdir()
        target.write_bytes(b"mine")
        with self.assertRaisesRegex(ValueError, "unrecognized"):
            recipes.restore(self.task, self.kit, {"sound"}, "cpu")
        self.assertEqual(target.read_bytes(), b"mine")


if __name__ == "__main__":
    unittest.main()
