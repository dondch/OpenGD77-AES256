"""On-off keyed IQ files in the bench convention (2 Msps, 1 s loop, tone 250 kHz above LO).

The bit pattern for a given rate is numpy's default_rng(baud), so the host that decodes
the capture can regenerate it instead of being handed it.
"""
import os
import sys

import numpy as np

FS, OFFSET, PEAK = 2_000_000, 250_000, 120.0


def pattern(baud):
    return np.random.default_rng(baud).integers(0, 2, baud)


if __name__ == "__main__":
    out = sys.argv[1]
    for baud in (50, 200, 500, 1000):
        bits = pattern(baud)
        env = np.repeat(bits, FS // baud).astype(np.float64)
        t = np.arange(FS, dtype=np.float64) / FS
        z = PEAK * env * np.exp(2j * np.pi * OFFSET * t)
        iq = np.empty(2 * FS, dtype=np.int8)
        iq[0::2] = np.round(z.real)
        iq[1::2] = np.round(z.imag)
        iq.tofile(os.path.join(out, "ook%d.iq" % baud))
        print("ook%d.iq  %d bits, %d ones" % (baud, baud, bits.sum()))
