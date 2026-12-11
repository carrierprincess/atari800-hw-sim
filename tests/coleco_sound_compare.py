#!/usr/bin/env python3
"""Compare the sound a television made of a ColecoVision's RF lead with MAME's recording of the
same game.

usage: coleco_sound_compare.py ours.wav mame.wav [seconds]

Ours is the set's speaker lead (tests/blocks/colecovision_test.c, CV_WAV): the SN76489's output
put on the 4.5 MHz sound carrier by the console and taken off it by the set's FM detector, which
de-emphasizes it (75 us, tv.h). MAME's is the chip's output as its driver mixes it. MAME's is
put through the same de-emphasis, so like is compared with like; both are cut into 20 ms
windows. The two are lined up by their loudness (each starts at its own power on), and over the
windows where both are sounding the test compares their spectra (100 Hz to 8 kHz; 1.0 is the
same shape) and their strongest pitch.

Prints one line per finding and a last line with the verdict; exits 1 on a mismatch: fewer than
90% of the sounding windows with a spectrum alike to 0.8 or better, or fewer than 90% with the
same strongest pitch (within 1.5%)."""
import sys
import wave

import numpy as np

WIN = 0.020


def load(path):
    w = wave.open(path)
    rate, n, ch, width = w.getframerate(), w.getnframes(), w.getnchannels(), w.getsampwidth()
    if width != 2:
        sys.exit("%s: want 16-bit samples" % path)
    x = np.frombuffer(w.readframes(n), dtype="<i2").astype(np.float64).reshape(-1, ch).mean(axis=1) / 32768.0
    return x, float(rate)


def deemphasis(x, rate, tau=75e-6):
    from scipy.signal import lfilter
    a = 1.0 - np.exp(-1.0 / (rate * tau))
    return lfilter([a], [1.0, a - 1.0], x)


def windows(x, rate):
    n = int(WIN * rate)
    k = len(x) // n
    w = x[:k * n].reshape(k, n)
    w = w - w.mean(axis=1, keepdims=True)
    rms = np.sqrt((w ** 2).mean(axis=1))
    spec = np.abs(np.fft.rfft(w * np.hanning(n), n=4 * n, axis=1))
    freqs = np.fft.rfftfreq(4 * n, 1.0 / rate)
    band = (freqs >= 100) & (freqs <= 8000)
    # the spectra on a common frequency grid (25 Hz steps), so different rates compare
    grid = np.arange(100, 8000, 25.0)
    g = np.array([np.interp(grid, freqs[band], s[band]) for s in spec])
    peak = grid[np.argmax(g, axis=1)]
    return rms, g, peak


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    ours, r1 = load(sys.argv[1])
    mame, r2 = load(sys.argv[2])
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else None
    mame = deemphasis(mame, r2)
    a_rms, a_g, a_pk = windows(ours, r1)
    b_rms, b_g, b_pk = windows(mame, r2)
    print("ours: %.2f s at %.1f Hz; MAME: %.2f s at %.1f Hz" % (len(ours) / r1, r1, len(mame) / r2, r2))
    # loudness envelopes in dB, lined up within 2 s either way
    ea = 20 * np.log10(a_rms + 1e-6)
    eb = 20 * np.log10(b_rms + 1e-6)
    ea -= ea.mean()
    eb -= eb.mean()
    best, lag = -2.0, 0
    for L in range(-100, 101):
        if L >= 0:
            x, y = ea[L:], eb[:len(ea) - L]
        else:
            x, y = ea[:L], eb[-L:len(ea)]
        m = min(len(x), len(y))
        if m < 50:
            continue
        x, y = x[:m], y[:m]
        c = float(np.corrcoef(x, y)[0, 1])
        if c > best:
            best, lag = c, L
    print("lined up: ours window n is MAME's window n%+d (%.0f ms); loudness correlation %.3f" % (-lag, -lag * WIN * 1000, best))
    ia = np.arange(max(0, lag), len(a_rms))
    ib = ia - lag
    keep = ib < len(b_rms)
    ia, ib = ia[keep], ib[keep]
    if secs:
        ia, ib = ia[:int(secs / WIN)], ib[:int(secs / WIN)]
    loud_a = a_rms[ia] > 0.02 * a_rms.max()
    loud_b = b_rms[ib] > 0.02 * b_rms.max()
    both = loud_a & loud_b
    only = int((loud_a ^ loud_b).sum())
    ia, ib = ia[both], ib[both]
    if len(ia) == 0:
        print("FAIL: no window where both sound")
        return 1
    sa, sb = a_g[ia], b_g[ib]
    cos = (sa * sb).sum(axis=1) / (np.linalg.norm(sa, axis=1) * np.linalg.norm(sb, axis=1) + 1e-12)
    pitch = np.abs(a_pk[ia] - b_pk[ib]) <= np.maximum(0.015 * b_pk[ib], 25.0)
    alike = float((cos >= 0.8).mean())
    same_pitch = float(pitch.mean())
    lvl = 20 * np.log10(a_rms[ia] / b_rms[ib])
    print("%d windows of 20 ms where both sound (%d where only one does); spectra alike to 0.8 or better: %.1f%%, "
          "median likeness %.3f; same strongest pitch: %.1f%%; level ours over MAME's %.1f dB (spread %.1f dB)"
          % (len(ia), only, 100 * alike, float(np.median(cos)), 100 * same_pitch, float(np.median(lvl)),
             float(np.percentile(lvl, 90) - np.percentile(lvl, 10))))
    ok = alike >= 0.9 and same_pitch >= 0.9
    print("%s: %d windows compared, %.1f%% alike, %.1f%% same pitch" % ("ok" if ok else "FAIL", len(ia), 100 * alike, 100 * same_pitch))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
