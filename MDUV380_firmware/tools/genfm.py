"""Sine-FM test signals in the bench convention (2 Msps, 1 s loop, 250 kHz above LO).

The carrier sits CENTRE Hz above the nominal frequency and swings +/- DEV around it, so
its offset from the receiver's channel never changes sign. Register 0x20 reads the
magnitude of that offset, so a modulation that crossed zero would fold over.
"""
import os
import sys

import numpy as np

FS, OFFSET, PEAK = 2_000_000, 250_000, 120.0
CENTRE, DEV = 3000, 2000
TONES = [50, 100, 200, 400, 700, 1000, 1500, 2500]


def gen(fm):
    t = np.arange(FS, dtype=np.float64) / FS
    phase = 2 * np.pi * (OFFSET + CENTRE) * t - (DEV / fm) * np.cos(2 * np.pi * fm * t)
    z = PEAK * np.exp(1j * phase)
    iq = np.empty(2 * FS, dtype=np.int8)
    iq[0::2] = np.round(z.real)
    iq[1::2] = np.round(z.imag)
    return iq


if __name__ == "__main__":
    for fm in TONES:
        gen(fm).tofile(os.path.join(sys.argv[1], "fm%d.iq" % fm))
    print("wrote", ", ".join("fm%d.iq" % fm for fm in TONES))
