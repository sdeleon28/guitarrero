#!/usr/bin/env python3
"""Converts the cabinet impulse responses in assets/cabs into the raw format the app embeds.

Each output file is mono 32-bit float little-endian at 48 kHz, with leading
silence removed, limited to 4096 samples, and level matched so that switching
cabinets does not change the volume.

Requires numpy and scipy. Outputs are committed, so this only needs to run
when the source WAV files change.
"""
import pathlib
import sys

import numpy as np
from scipy import signal
from scipy.io import wavfile

TARGET_RATE = 48000
MAX_TAPS = 4096
FADE = 256


def load(path):
    rate, data = wavfile.read(path)
    if data.dtype.kind == "i":
        data = data.astype(np.float64) / float(2 ** (8 * data.dtype.itemsize - 1))
    else:
        data = data.astype(np.float64)
    if data.ndim > 1:
        data = data[:, 0]
    return rate, data


def process(path, out_path):
    rate, ir = load(path)
    if rate != TARGET_RATE:
        g = np.gcd(TARGET_RATE, rate)
        ir = signal.resample_poly(ir, TARGET_RATE // g, rate // g)

    # Drop the pre-delay: start a few samples before the first significant energy.
    peak = np.max(np.abs(ir))
    start = max(0, int(np.argmax(np.abs(ir) > peak * 0.03)) - 4)
    ir = ir[start:start + MAX_TAPS].copy()
    if len(ir) == MAX_TAPS:
        ir[-FADE:] *= 0.5 * (1.0 + np.cos(np.pi * np.arange(FADE) / FADE))

    # Level match on the average power between 100 Hz and 4 kHz, on a log frequency axis.
    freqs = np.geomspace(100.0, 4000.0, 200)
    _, h = signal.freqz(ir, worN=freqs, fs=TARGET_RATE)
    level = np.sqrt(np.mean(np.abs(h) ** 2))
    ir /= level

    ir.astype("<f4").tofile(out_path)
    print(f"{path.name}: {rate} Hz -> {len(ir)} taps, trimmed {start}, gain {-20 * np.log10(level):+.1f} dB")


def main():
    cab_dir = pathlib.Path(__file__).resolve().parent.parent / "assets" / "cabs"
    out_dir = cab_dir / "processed"
    out_dir.mkdir(exist_ok=True)
    wavs = sorted(cab_dir.glob("*.wav"))
    if not wavs:
        sys.exit("no WAV files found in " + str(cab_dir))
    for wav in wavs:
        process(wav, out_dir / (wav.stem + ".f32"))


if __name__ == "__main__":
    main()
