"""Receive 2-FSK through AT1846S register 0x20 and count bit errors.

0x20 reads the magnitude of the carrier's frequency offset through a single-pole low-pass
of about 37 ms. That is far too slow for data as it stands, but the reading is clean
enough to undo the filter: x = y + tau * dy/dt restores the frequency, at the price of
amplifying the reading's noise, which a half-bit moving average then takes back down.

The transmitter hops between +1 kHz and +5 kHz from the channel (never crossing zero,
because the register cannot tell the sign) with a known pseudo-random pattern.

    python fsktest.py TXVGA RATES [SPACE_HZ,MARK_HZ]     e.g.  fsktest.py 30 300,1200 1000,3000
"""
import subprocess
import sys

import numpy as np

import amlisten
import at1846s_probe as p2
import oobsens as sens
from genook import pattern

settle = p2.settle
F0 = 433_502_500
REG = 0x20
N = 20480
TXVGA = int(sys.argv[1])
RATES = [int(v) for v in sys.argv[2].split(",")]
SPACE_HZ, MARK_HZ = [float(v) for v in (sys.argv[3] if len(sys.argv) > 3 else "1000,5000").split(",")]

GEN = r'''
import sys, os, numpy as np
FS, OFFSET, PEAK = 2000000, 250000, 120.0
for baud in [int(v) for v in sys.argv[1].split(",")]:
    bits = np.random.default_rng(baud).integers(0, 2, baud)
    f = np.repeat(np.where(bits == 1, float(sys.argv[3]), float(sys.argv[2])), FS // baud) + OFFSET
    f = np.concatenate([f, np.full(FS - len(f), f[-1])])
    z = PEAK * np.exp(2j * np.pi * np.cumsum(f) / FS)
    iq = np.empty(2 * FS, dtype=np.int8); iq[0::2] = np.round(z.real); iq[1::2] = np.round(z.imag)
    iq.tofile(os.path.expanduser("~/fsk%d.iq" % baud))
'''


def capture(ser):
    import struct
    ser.reset_input_buffer()
    ser.write(struct.pack(">BBIHB", ord("C"), 0xB6, settle.mhz(F0 / 1e6), N, REG))
    ser.flush()
    r = settle.readExact(ser, 10)
    if len(r) < 10 or r[1] != 0xB6:
        sys.exit("bad capture reply: %s" % r.hex())
    count = (r[2] << 8) | r[3]
    elapsedUs = int.from_bytes(r[6:10], "big")
    raw = np.frombuffer(amlisten.readFb(ser, count * 2), dtype=">u2").astype(np.float64)
    return raw, count / (elapsedUs / 1e6)


def decode(y, fs, baud, tau):
    bits = pattern(baud)
    x = y[1:] + tau * np.diff(y) * fs
    k = max(1, int(round(fs / baud / 2)))
    x = np.convolve(x, np.ones(k) / k, mode="same")
    x = x[int(0.15 * fs):]                      # skip the low-pass charging after the restart
    thr = (np.percentile(x, 15) + np.percentile(x, 85)) / 2.0
    t = np.arange(len(x)) / fs
    xc = x - x.mean()

    def score(ph, scale, step=1):
        idx = np.floor(t[::step] * baud * scale + ph).astype(np.int64) % baud
        return float(np.dot(xc[::step], bits[idx] - 0.5))

    # Coarse over every bit offset on a thinned signal, then fine around the winner: the
    # brute-force search is otherwise quadratic in the bit rate.
    coarse = max(np.arange(0, baud, 0.25), key=lambda ph: score(ph, 1.0, 4))
    best = (-1e30, 0.0, 1.0)
    for scale in (0.9996, 0.9998, 1.0, 1.0002, 1.0004):
        for ph in coarse + np.arange(-1.5, 1.5, 0.0625):
            c = score(ph, scale)
            if c > best[0]:
                best = (c, ph, scale)
    pos = t * baud * best[2] + best[1]
    bitNo = np.floor(pos).astype(np.int64)
    frac = pos - bitNo
    errs = total = 0
    for b in range(bitNo[0] + 1, bitNo[-1]):
        sel = (bitNo == b) & (frac > 0.3) & (frac < 0.7)
        if not sel.any():
            continue
        total += 1
        if (x[sel].mean() > thr) != bool(bits[b % baud]):
            errs += 1
    return total, errs, np.percentile(x, 15), np.percentile(x, 85)


subprocess.run(["wsl", "-d", "Ubuntu-24.04", "python3", "-c", GEN, ",".join(map(str, RATES)), str(SPACE_HZ), str(MARK_HZ)], check=True)
ser = p2.openRadio()
ser.timeout = 30
try:
    for baud in RATES:
        if not sens.txStart(F0, TXVGA, "fsk%d.iq" % baud):
            print("transmitter did not start"); continue
        amlisten.cpsScreen(ser, 0)
        y, fs = capture(ser)
        amlisten.cpsScreen(ser, 5)
        sens.txStop()
        np.save("fskcap%d.npy" % baud, y)
        results = [(decode(y, fs, baud, tau), tau) for tau in (0.030, 0.034, 0.037, 0.040, 0.044)]
        (total, errs, lo, hi), tau = min(results, key=lambda r: r[0][1])
        print("%5d baud  fs %.0f Hz  best tau %.0f ms  space/mark level %.0f/%.0f  bits %5d  errors %4d  BER %.4f"
              % (baud, fs, tau * 1000, lo, hi, total, errs, errs / max(total, 1)))
finally:
    sens.txStop()
    try:
        amlisten.cpsScreen(ser, 5)
    except Exception:
        pass
    ser.close()
