"""How fast does register 0x20 follow frequency modulation?

The HackRF sends a carrier 3 kHz above the channel, sine-modulated +/- 2 kHz at fm. The
settle probe samples 0x20 at ~7 kHz without restarting the receiver, and a least-squares
sinusoid at exactly fm is fitted to the samples, on the firmware's own timestamps. The
fitted amplitude against fm is the tap's frequency response.
"""
import math
import sys

import numpy as np

import at1846s_probe as p2
import oobsens as sens
from genfm import DEV, TONES

settle = p2.settle
F0 = 433_502_500
REG = 0x20
TXVGA = int(sys.argv[1])
REG5A = [int(v, 0) for v in sys.argv[2].split(",")]


def fit(tUs, y, fm):
    t = np.asarray(tUs, dtype=np.float64) * 1e-6
    w = 2.0 * math.pi * fm
    A = np.column_stack([np.ones_like(t), np.cos(w * t), np.sin(w * t)])
    coef, *_ = np.linalg.lstsq(A, np.asarray(y, dtype=np.float64), rcond=None)
    return float(coef[0]), math.hypot(coef[1], coef[2])


def measure(ser, fm, reps=5):
    f = settle.mhz(F0 / 1e6)
    mode = settle.modeByte("fast", fm=True)
    means, amps, rate = [], [], 0.0
    for _ in range(reps):
        samples, _retune, _read = settle.probe(ser, f, f, mode, nSamples=settle.MAX_SAMPLES,
                                               intervalUs=0, reg=REG)
        tUs = [s[0] for s in samples]
        y = [(s[1] << 8) | s[2] for s in samples]
        mean, amp = fit(tUs, y, fm)
        means.append(mean); amps.append(amp)
        rate = (len(tUs) - 1) / ((tUs[-1] - tUs[0]) * 1e-6)
    return float(np.mean(means)), float(np.mean(amps)), rate, len(tUs)


ser = p2.openRadio()
stock = settle.readReg(ser, 0x5A)
try:
    for value in REG5A:
        settle.writeReg(ser, 0x5A, value)
        print("0x5A = %04X (read back %04X)" % (value, settle.readReg(ser, 0x5A)))
        print("   fm Hz   mean   amplitude   counts per Hz of deviation   vs lowest tone")
        ref = None
        for fm in TONES:
            if not sens.txStart(F0, TXVGA, "fm%d.iq" % fm):
                print("   transmitter did not start"); continue
            mean, amp, rate, n = measure(ser, fm)
            sens.txStop()
            ref = ref or amp
            print("  %6d  %6.0f  %9.0f  %10.2f  %18.1f dB" % (fm, mean, amp, amp / DEV,
                                                              20 * math.log10(max(amp, 1e-9) / ref)))
        print("   (%d samples per window at %.0f Hz)" % (n, rate))
finally:
    sens.txStop()
    settle.writeReg(ser, 0x5A, stock)
    print("0x5A restored to %04X" % settle.readReg(ser, 0x5A))
    ser.close()
