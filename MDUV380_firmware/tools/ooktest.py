"""Receive on-off keying through the RSSI register and count bit errors.

The transmitter loops a known pseudo-random pattern; the radio records rssi_db with
CPS 0xB0; the pattern is regenerated here, aligned by correlation, and each bit is decided
from the middle half of its samples against a fixed mid-level threshold.
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import at1846s_probe as p2
import oobsens as sens
from genook import pattern

import amlisten

TXVGA = int(sys.argv[1])
N = 20000


def decode(rssi, fs, baud):
    bits = pattern(baud)
    x = rssi.astype(np.float64)
    lo, hi = np.percentile(x, 10), np.percentile(x, 90)
    thr = (lo + hi) / 2.0
    t = np.arange(len(x)) / fs
    best = (-1e18, 0.0, 1.0)
    for scale in (0.9996, 0.9998, 1.0, 1.0002, 1.0004):
        for ph in np.arange(0, baud, 0.125):
            idx = np.floor(t * baud * scale + ph).astype(np.int64) % baud
            c = float(np.dot(x - x.mean(), bits[idx] - 0.5))
            if c > best[0]:
                best = (c, ph, scale)
    _, ph, scale = best
    pos = t * baud * scale + ph
    bitNo = np.floor(pos).astype(np.int64)
    frac = pos - bitNo
    errs = total = 0
    for b in range(bitNo[0] + 1, bitNo[-1]):
        sel = (bitNo == b) & (frac > 0.25) & (frac < 0.75)
        if not sel.any():
            continue
        total += 1
        if (x[sel].mean() > thr) != bool(bits[b % baud]):
            errs += 1
    return lo, hi, total, errs


ser = p2.openRadio()
ser.timeout = 30
try:
    for baud, ct in ((50, 0), (200, 0), (500, 0), (1000, 0), (200, 3), (50, 3)):
        if not sens.txStart(amlisten.CARRIER_HZ, TXVGA, "ook%d.iq" % baud):
            print("transmitter did not start"); continue
        amlisten.cpsScreen(ser, 0)
        count, rate, elapsedUs = amlisten.capture(ser, N, ct)
        raw = np.frombuffer(amlisten.readFb(ser, count), dtype=np.uint8)
        amlisten.cpsScreen(ser, 5)
        sens.txStop()
        fs = count / (elapsedUs / 1e6)
        lo, hi, total, errs = decode(raw, fs, baud)
        print("%5d baud  rssi_ct_u %d  fs %.0f Hz  off/on level %.0f/%.0f  bits %5d  errors %4d  BER %.4f"
              % (baud, ct, fs, lo, hi, total, errs, errs / max(total, 1)))
finally:
    sens.txStop()
    try:
        amlisten.cpsScreen(ser, 5)
    except Exception:
        pass
    ser.close()
