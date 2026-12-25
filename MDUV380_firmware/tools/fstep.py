"""Step response of register 0x20 to a frequency step.

The HackRF hops between +1 kHz and +5 kHz from the channel twice a second (250 ms each).
The host polls 0x20 as fast as USB allows and folds the readings onto one 500 ms period,
which shows how long the register takes to follow a step.
"""
import os
import subprocess
import sys
import time

import numpy as np

import at1846s_probe as p2
import oobsens as sens

settle = p2.settle
F0 = 433_502_500
TXVGA = int(sys.argv[1])

GEN = r'''
import numpy as np
FS, OFFSET, PEAK = 2000000, 250000, 120.0
f = np.where((np.arange(FS) // (FS // 4)) % 2 == 0, 1000.0, 5000.0) + OFFSET
z = PEAK * np.exp(2j * np.pi * np.cumsum(f) / FS)
iq = np.empty(2 * FS, dtype=np.int8); iq[0::2] = np.round(z.real); iq[1::2] = np.round(z.imag)
iq.tofile(__import__("os").path.expanduser("~/fstep.iq"))
'''
subprocess.run(["wsl", "-d", "Ubuntu-24.04", "python3", "-c", GEN], check=True)

ser = p2.openRadio()
p2.ecoLevel(ser, 0)
mode = settle.modeByte("latch", fm=True)
try:
    for label, iq, f in (("static +1 kHz", "am0.iq", F0 + 1000), ("static +5 kHz", "am0.iq", F0 + 5000),
                         ("hopping 1 <-> 5 kHz", "fstep.iq", F0)):
        if not sens.txStart(f, TXVGA, iq):
            print("transmitter did not start"); continue
        settle.sessionBegin(ser, settle.mhz(F0 / 1e6), mode)
        time.sleep(0.2)
        t0 = time.perf_counter()
        ts, vs = [], []
        while time.perf_counter() - t0 < 2.0:  # a session lapses ~2.6 s after its last session command
            v = settle.dumpPage(ser, 0, 0x20, 1).get(0x20)
            if v is not None:
                ts.append(time.perf_counter() - t0); vs.append(v)
        settle.sessionEnd(ser)
        sens.txStop()
        ts, vs = np.array(ts), np.array(vs, dtype=float)
        print("%-22s %d reads at %.0f/s  min %6.0f  median %6.0f  max %6.0f  sd %5.0f"
              % (label, len(vs), len(vs) / 2.0, vs.min(), np.median(vs), vs.max(), vs.std()))
        if iq == "fstep.iq":
            # fold on the 0.5 s period; the phase is unknown, so rotate to put the rising edge at 0
            best = None
            for shift in np.arange(0, 0.5, 0.005):
                ph = (ts + shift) % 0.5
                lo, hi = vs[ph < 0.25].mean(), vs[ph >= 0.25].mean()
                if best is None or hi - lo > best[0]:
                    best = (hi - lo, shift)
            ph = (ts + best[1]) % 0.5
            print("   folded on 500 ms (step up at 250 ms):")
            for a in range(0, 500, 25):
                sel = (ph * 1000 >= a) & (ph * 1000 < a + 25)
                if sel.any():
                    print("   %3d-%3d ms  %6.0f" % (a, a + 25, vs[sel].mean()))
finally:
    sens.txStop()
    ser.close()
