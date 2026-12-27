"""Source-preserving audio processing for the 1996 US sound inventory."""
import math
from functools import lru_cache

import numpy as np
import soxr
from scipy import ndimage, signal

from sound_model import WINDOW

MASTER = 48000
PLAY = 44100
PEAK = 10 ** (-0.36 / 20)
OVERLAP = 24576
HOP = WINDOW - 2 * OVERLAP


def db(x):
    return 20 * math.log10(max(float(x), 1e-10))


def rms(x):
    return math.sqrt(max(float(np.dot(x, x)) / max(1, len(x)), 0.0))


def exact_resample(x, rate, target, size):
    # Align the extended left edge to an integer output frame. Holding the
    # boundary sample avoids a manufactured zero crossing at a loop point.
    pad = 2 * (rate // math.gcd(rate, target))
    offset = pad * target // rate
    extended = np.pad(x, pad, mode="edge")
    result = soxr.resample(extended, rate, target, "VHQ")[offset:offset+size].copy()
    if len(result) != size or not np.isfinite(result).all():
        raise ValueError("Bad resampling result")
    return result


def source_base(x, rate):
    if rate == 11025:
        # Only the 8-bit low-rate movie tracks have a strong drifting bias.
        highpass = signal.butter(2, 16, btype="highpass", fs=rate, output="sos")
        x = signal.sosfiltfilt(highpass, x).astype(np.float32)
        count = min(len(x) // 2, round(rate * .002))
        edge = np.sin(np.linspace(0, np.pi / 2, count)) ** 2
        x[:count] *= edge
        x[-count:] *= edge[::-1]
    return exact_resample(x, rate, MASTER, round(len(x) * MASTER / rate))


def quiet_ranges(x):
    # Keep digital leaders, tails and interior pauses. Treat isolated zero
    # crossings as part of the waveform, never as a gate.
    quiet = x == 0
    edges = np.flatnonzero(np.diff(quiet, prepend=False, append=False))
    return [(int(a), int(b)) for a, b in edges.reshape(-1, 2)
            if a == 0 or b == len(x) or b - a >= 256]


def preserve_edges(y, original, rate, target, pauses):
    if rate == 22050:
        count = min(len(y)//2, round(target*.0015))
        # Ease back to the actual two loop endpoints with a short linear
        # interpolation. No crossfade between unrelated ends of a one-shot.
        env = np.sin(np.linspace(0, np.pi / 2, count)) ** 2
        for begin, w in ((0, env), (len(y)-count, env[::-1])):
            indices = np.arange(begin, begin+count) * rate / target
            lo = max(0, int(indices[0])-1)
            hi = min(len(original), int(indices[-1])+2)
            src = np.interp(indices, np.arange(lo, hi), original[lo:hi])
            segment = y[begin:begin+count]
            segment[:] = w * segment + (1-w) * src
    for a, b in pauses:
        y[round(a*target/rate):round(b*target/rate)] = 0


def weighted_level(x):
    """K weighting at 48 kHz. Use a whole-clip estimate below 400 ms."""
    filters = np.array([
        [1.53512485958697, -2.69169618940638, 1.19839281085285, 1, -1.69065929318241, .73248077421585],
        [1, -2, 1, 1, -1.99004745483398, .99007225036621],
    ])
    w = signal.sosfilt(filters, x)
    if len(w) < 19200:
        return db(rms(w)) - .691
    w *= w
    power = w[:len(w)//4800*4800].reshape(-1, 4800).mean(axis=1)
    blocks = np.convolve(power, np.full(4, .25), mode="valid")
    active = blocks[blocks > 10 ** ((-70 + .691) / 10)]
    if not len(active):
        return -200.
    active = active[active >= .1 * np.mean(active)]
    return float(-.691 + 10 * np.log10(np.mean(active)))


def oversampled_peaks(x, rate):
    # Bounded memory even on the longest movie. Each cell represents
    # roughly a millisecond. Guard samples are discarded at joins.
    cell = 48 if rate == MASTER else 49
    result = []
    step = cell * 2000
    for i in range(0, len(x), step):
        end = min(i+step, len(x))
        start = max(0, i-512)
        part = soxr.resample(x[start:end+512], rate, rate*4, "VHQ")
        v = np.abs(part[(i-start)*4:(end-start)*4])
        result.append(np.maximum.reduceat(v, np.arange(0, len(v), cell*4)))
    return np.concatenate(result)


def control_impulses(x, rate, pauses, peak):
    # A millisecond-scale gain envelope can cover most of a short impact.
    # Reduce only the overshoots on a 4x grid and return their band-limited
    # correction to the original sample positions. Work on bounded regions
    # with guard samples at joins, even for several-minute movie tracks.
    cell = 48 if rate == MASTER else 49
    size = cell * 500
    for start in range(0, len(x), size):
        end = min(len(x), start + size)
        if peak[start//cell:start//cell+500].max() <= PEAK:
            continue
        lo = max(0, start-512)
        work = x[lo:end+512].copy()
        for _ in range(6):
            grid = soxr.resample(work, rate, rate*4, "VHQ")
            err = np.clip(grid, -PEAK, PEAK) - grid
            if float(np.max(np.abs(err))) < .0001:
                break
            work += 1.25 * soxr.resample(err, rate*4, rate, "VHQ")
        x[start:end] = work[start-lo:end-lo]
    for a, b in pauses:
        x[a:b] = 0


def headroom(x, rate, pauses=()):
    peak = oversampled_peaks(x, rate)
    raw_peak = float(np.max(np.abs(x)))
    initial = max(float(peak.max()), raw_peak)
    if initial <= PEAK:
        return db(initial), db(initial), 0
    control_impulses(x, rate, pauses, peak)
    final = max(float(oversampled_peaks(x, rate).max()), float(np.max(np.abs(x))))
    if final > PEAK:
        x *= PEAK / final
        final = PEAK
    return db(initial), db(final), int(np.sum(peak > PEAK))


def blocks(x):
    width = 480
    padded = np.pad(x, (0, -len(x) % width)).reshape(-1, width)
    return np.sqrt(np.mean(padded*padded, axis=1))


@lru_cache(maxsize=16)
def fir(low, high):
    return signal.firwin(321, [low, high], pass_zero=False, fs=MASTER,
                         window=("kaiser", 9)).astype(np.float32)


def band(x, low, high):
    return signal.oaconvolve(x, fir(low, high), mode="same")


def estimate(x, rate):
    frames = np.lib.stride_tricks.sliding_window_view(x, 2048)[::480]
    spectrum = np.abs(np.fft.rfft(frames * np.hanning(2048), axis=1))
    mass = np.cumsum(spectrum.sum(axis=0))
    hz = np.searchsorted(mass, .983 * mass[-1]) * MASTER / 2048
    return int(np.clip(hz, 4000, rate * .47))


def candidate(x, model, rate, seed, mode, trials, music=False):
    nominal = 9700 if rate == 22050 else 4800
    cutoff = nominal if mode == "fixed" else estimate(x, rate)
    # Sum only the high residual. Do not substitute the low part of
    # the prediction, even in the adaptive mode.
    floor = 10000 if rate == 22050 else 5000
    if mode != "fixed":
        floor = min(floor, max(8600 if rate == 22050 else 4700, cutoff + 550))
    if music:
        floor = max(floor, 10000)
    ref = blocks(x)
    high_ref = blocks(band(x, rate//6, int(rate*.445)))
    gate = np.minimum(1, np.maximum(0, (ref - .0004) / .006))
    # A quiet or dark passage cannot gain a new bed of hiss.
    maximum = np.minimum(ref * (.075 if music else .13), high_ref * .48) * gate
    if float(np.max(maximum)) <= 1e-6:
        return np.zeros_like(x), dict(mode="quiet", cutoff=cutoff, floor=floor)
    best = None
    for trial in range(trials):
        prediction = model(x, cutoff, (seed + trial) % (2**31))
        residual = band(prediction, floor, 18700)
        before = blocks(residual)
        gains = np.minimum(1, maximum / np.maximum(before, 1e-9))
        gains = ndimage.minimum_filter1d(gains, 3, mode="nearest")
        gains = ndimage.gaussian_filter1d(gains, .7, mode="nearest")
        residual *= np.interp(np.arange(WINDOW), np.arange(len(gains))*480+239.5, gains)
        after = blocks(residual)
        dot = float(np.dot(after, high_ref))
        corr = dot / max(1e-12, float(np.linalg.norm(after)*np.linalg.norm(high_ref)))
        ratio = rms(residual)/max(rms(x), 1e-9)
        score = corr - .04 * max(0, -36 - db(ratio))
        if best is None or score > best[0]:
            best = (score, residual, dict(mode=mode, cutoff=cutoff, floor=floor, trial=trial,
                                         similarity=corr, addition_db=db(ratio)))
    if best[2]["similarity"] < .5:
        best[2]["mode"] = "guarded"
        return np.zeros_like(x), best[2]
    return best[1], best[2]


def restore(x, model, rate, seed, mode="adaptive", trials=1, music=False):
    if mode == "resample" or len(x) < 1800 or np.max(np.abs(x)) <= .0004:
        return x.copy(), []
    count = max(1, math.ceil((len(x) - 2 * OVERLAP) / HOP))
    padded = WINDOW + (count-1)*HOP
    left = (padded - len(x)) // 2
    v = np.pad(x, (left, padded-len(x)-left), mode="reflect")
    delta = np.zeros_like(v)
    fade = np.sin(np.linspace(0, np.pi/2, 2*OVERLAP, dtype=np.float32))**2
    stats = []
    for j in range(count):
        pos = j * HOP
        high, record = candidate(v[pos:pos+WINDOW], model, rate, seed+101*j, mode, trials, music)
        if pos:
            high[:len(fade)] *= fade
        if j+1 < count:
            high[-len(fade):] *= 1-fade
        delta[pos:pos+WINDOW] += high
        stats.append(record)
    return x + delta[left:left+len(x)], stats


def encode(x, rate, model, seed, mode, trials, music):
    if x.dtype != np.float32 or x.ndim != 1 or not np.isfinite(x).all():
        raise ValueError("Expected finite mono input")
    pauses = quiet_ranges(x)
    base = source_base(x, rate)
    master, windows = restore(base, model, rate, seed, mode, trials, music)
    preserve_edges(base, x, rate, MASTER, pauses)
    original_level = weighted_level(base)
    preserve_edges(master, x, rate, MASTER, pauses)
    added = db(rms(master-base) / max(1e-9, rms(base)))
    orig_peak, peak, limited = headroom(
        master, MASTER, [(round(a*MASTER/rate), round(b*MASTER/rate)) for a, b in pauses])
    delta = weighted_level(master) - original_level
    if not np.isfinite(delta) or abs(delta) > 1:
        raise ValueError(f"Loudness changed by {delta:.3f} LU")
    frames = len(x) * (PLAY // rate)
    playback = exact_resample(master, MASTER, PLAY, frames)
    preserve_edges(playback, x, rate, PLAY, pauses)
    _, ppeak, plimited = headroom(
        playback, PLAY, [(a*(PLAY//rate), b*(PLAY//rate)) for a, b in pauses])
    pcm = np.rint(playback * 32768).astype("<i2")
    for a, b in pauses:
        if np.any(pcm[a * (PLAY//rate):b * (PLAY//rate)]):
            raise ValueError("Audio leaked into a pause")
    report = dict(mode=mode if windows else "resample", windows=windows,
                  added_db=added, before_db=orig_peak, master_dbtp=peak, playback_dbtp=ppeak,
                  limited_ms=limited, playback_limited=plimited, loudness_delta=delta,
                  base_loudness=original_level, frames=frames, master_frames=len(master),
                  rate=rate, pauses=len(pauses), dc_in=float(x.mean()), dc_out=float(master.mean()))
    return master, pcm, report
