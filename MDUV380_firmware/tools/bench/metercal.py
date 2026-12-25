"""Calibrate the sweep's neighbour-meter to RSSI conversion.

The sweep reads RSSI and the two neighbour meters about 4 ms after each retune, with
rssi_ct_u = 1. This reproduces that with the settle probe (CPS 0xA1: park, retune, sample
one register every ~142 us with timestamps) for a carrier at a range of levels:

  tuned ON the carrier            -> RSSI (0x1B hi)
  tuned 12.5 kHz BELOW the carrier -> upper meter (0x23 hi)
  tuned 12.5 kHz ABOVE the carrier -> lower meter (0x23 lo)

and prints the lift of each over its own no-carrier reading at the same instant, which is
exactly the pair of numbers the conversion has to relate.
"""
import json
import statistics as S
import sys
import time

import scanbench as sb
from scanbench import settle
import scantest as st
import at1846s_probe as p2

F = 433_500_000
PARK = 433_000_000
LEVELS = [None, 14, 18, 22, 26, 30, 34, 38, 42]
WINDOW_MS = (3.6, 4.6)
REPS = 5


def sample(ser, tuneHz, reg, byte):
    mode = settle.modeByte("latch", fm=True)
    early, late = [], []
    for _ in range(REPS):
        samples, _retuneUs, _readUs = settle.probe(ser, settle.mhz(PARK / 1e6), settle.mhz(tuneHz / 1e6),
                                                   mode, nSamples=settle.MAX_SAMPLES, intervalUs=0, reg=reg)
        for tUs, hi, lo in samples:
            v = hi if byte == 0 else lo
            t = tUs / 1000.0
            if WINDOW_MS[0] <= t <= WINDOW_MS[1]:
                early.append(v)
            elif t >= 20.0:
                late.append(v)
    return S.mean(early), S.pstdev(early), S.mean(late)


ser = sb.openRadio()
rows = []
try:
    print("power saving", p2.ecoLevel(ser, 0))
    print("rssi_ct_u = 1 override:", settle.setOverrides(ser, [(0x5A, 0x02, 0xDB)]))
    st.stim([])
    for g in LEVELS:
        if g is not None:
            if not st.sens.txStart(F, g, "stim.iq"):
                print("transmitter did not start at", g)
                continue
            time.sleep(0.4)
        r = sample(ser, F, 0x1B, 0)
        u = sample(ser, F - 12500, 0x23, 0)
        l = sample(ser, F + 12500, 0x23, 1)
        if g is not None:
            st.sens.txStop()
        rows.append((g, r, u, l))
        print("txvga %-4s  at 4 ms: rssi %5.1f (sd %.1f)  upper %5.1f (sd %.1f)  lower %5.1f (sd %.1f)   settled: %5.1f %5.1f %5.1f"
              % (g, r[0], r[1], u[0], u[1], l[0], l[1], r[2], u[2], l[2]))
    base = rows[0]
    print("\nlift over the no-carrier reading at 4 ms (and settled)")
    print("txvga   rssi   upper  lower   upper/rssi lower/rssi   | settled rssi upper lower")
    for g, r, u, l in rows[1:]:
        dr, du, dl = r[0] - base[1][0], u[0] - base[2][0], l[0] - base[3][0]
        print(" %2d    %5.1f  %5.1f  %5.1f     %5.2f      %5.2f      |  %5.1f %5.1f %5.1f"
              % (g, dr, du, dl, du / dr if dr > 2 else float("nan"), dl / dr if dr > 2 else float("nan"),
                 r[2] - base[1][2], u[2] - base[2][2], l[2] - base[3][2]))
    json.dump([(g, r, u, l) for g, r, u, l in rows], open("metercal.json", "w"))
finally:
    st.sens.txStop()
    settle.setOverrides(ser, [])
    ser.close()
