"""Synthetic DSP checks. No model, game or existing recording needed."""
from pathlib import Path
import sys
import unittest

import numpy as np
from scipy import signal

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from sound_dsp import MASTER, PLAY, encode, oversampled_peaks, rms, source_base


def fake_prediction(x, cutoff, seed):
    # Include both an unwanted low tone and broadband high noise.
    rng = np.random.default_rng(seed)
    low = np.sin(np.arange(len(x)) * 2 * np.pi * 600 / MASTER)
    return (.1 * rng.normal(size=len(x)) + .3 * low).astype(np.float32)


class DspTest(unittest.TestCase):
    def test_quiet(self):
        for n in (22, 133, 10240):
            x = np.zeros(n, dtype=np.float32)
            y, p, log = encode(x, 22050, fake_prediction, 0, "adaptive", 1, False)
            self.assertEqual(len(p), n*2)
            self.assertFalse(np.any(p))
            self.assertFalse(np.any(y))
            self.assertFalse(log["windows"])

    def test_protection(self):
        r = 22050
        noise = np.random.default_rng(81).normal(0, .05, r*6)
        x = np.pad(noise, (144, 600)).astype(np.float32)
        x[10000:20000] = 0
        y, pcm, log = encode(x, r, fake_prediction, 101, "adaptive", 2, True)
        self.assertEqual(len(pcm), 2*len(x))
        self.assertEqual(len(y), round(len(x)*MASTER/r))
        self.assertEqual(len(log["windows"]), 2)
        self.assertLess(abs(log["loudness_delta"]), .5)
        self.assertFalse(np.any(pcm[:288]) or np.any(pcm[-1200:]) or np.any(pcm[20000:40000]))
        diff = y - source_base(x, r)
        low = signal.sosfilt(signal.butter(8, 4000, fs=MASTER, output="sos"), diff)
        self.assertLess(rms(low[48000:-48000]), rms(diff)*.01)
        self.assertGreater(rms(diff), 1e-4)

    def test_bias_and_peaks(self):
        r = 11025
        t = np.arange(3*r)/r
        x = (.10 + .92*np.sin(t*2*np.pi*421)).astype(np.float32)
        x = np.clip(x, -1, .9999)
        y, pcm, log = encode(x, r, fake_prediction, 42, "fixed", 1, False)
        self.assertLess(abs(float(y.mean())), .002)
        self.assertEqual(len(pcm), len(x)*4)
        self.assertLess(max(oversampled_peaks(pcm.astype(np.float32)/32768, PLAY)), .967)
        self.assertLess(max(oversampled_peaks(y, MASTER)), .967)
        self.assertLess(abs(log["loudness_delta"]), 1)

    def test_short_attack(self):
        # A whole-clip gain change used to swallow a sharp, clipped impact.
        # Check the exported samples as well as the floating-point master.
        r = 22050
        x = np.zeros(r, dtype=np.float32)
        x[1500:1545] = np.tile([1., 1., -1.], 15)
        x[10990:11064] = np.tile([1., -1.], 37)
        x[11700:12000] = .12 * np.sin(np.arange(300) * .8)
        # Full-scale Nyquist bursts cannot meet both the peak and level
        # targets. The tool must flag this instead of delivering them.
        with self.assertRaisesRegex(ValueError, "Loudness changed"):
            encode(x, r, None, 10, "resample", 1, False)
        x[:11064] *= .75
        y, pcm, log = encode(x, r, None, 10, "resample", 1, False)
        self.assertGreater(log["limited_ms"], 0)
        self.assertLess(abs(log["loudness_delta"]), 1)
        self.assertLessEqual(max(oversampled_peaks(y, MASTER)), .967)
        self.assertLessEqual(max(oversampled_peaks(pcm.astype(np.float32)/32768, PLAY)), .967)
        self.assertFalse(np.any(pcm[2*1545:2*10990]))
        self.assertAlmostEqual(rms(x[11750:11950]),
                               rms(pcm[23500:23900].astype(np.float32)/32768), delta=.002)

    def test_transient_only(self):
        # An effect shorter than one model window still has a fixed endpoint.
        x = np.array([.005, -.01, .02, -.005], np.float32).repeat(32)
        y, p, log = encode(x, 22050, None, 10, "adaptive", 3, False)
        self.assertEqual(len(p), len(x)*2)
        self.assertFalse(log["windows"])
        self.assertAlmostEqual(float(y[0]), float(x[0]), places=6)
        self.assertAlmostEqual(float(p[-1])/32768, float(x[-1]), places=4)

    def test_loop(self):
        r = 22050
        x = np.random.default_rng(13).normal(0, .07, r//2).astype(np.float32)
        x[-1] = x[0]
        y, pcm, log = encode(x, r, fake_prediction, 103, "fixed", 1, False)
        self.assertEqual(pcm[-1], pcm[0])
        self.assertEqual(y[0], y[-1])
        self.assertEqual(y[0], x[0])


if __name__ == "__main__":
    unittest.main()
