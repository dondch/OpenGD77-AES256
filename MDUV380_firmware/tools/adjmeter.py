"""Characterise AT1846S register 0x23: two level meters beside the tuned channel.

Part 1 moves a carrier from -30 to +30 kHz around the tuned channel and reads 0x23 (hi and
lo bytes), rssi (0x1B hi) and the flag register 0x1C at each offset.
Part 2 holds the carrier at +12.5 kHz and steps its level.
Part 3 times how long 0x23 takes to settle after a real retune, with the settle probe.
"""
import subprocess
import sys
import time

import at1846s_probe as p2
import oobsens as sens
from stimhunt import GEN
import json

settle = p2.settle
F0 = 433_502_500
TXVGA = int(sys.argv[1])


def stim(offset, txvga):
    subprocess.run(["wsl", "-d", "Ubuntu-24.04", "python3", "-c", GEN,
                    json.dumps({"offset": offset, "fm": [], "am": None})], check=True)
    return sens.txStart(F0, txvga, "stim.iq")


def read(ser, mode, n=10):
    settle.sessionBegin(ser, settle.mhz(F0 / 1e6), mode)
    time.sleep(0.4)
    vals = {r: [] for r in (0x1B, 0x1C, 0x23, 0x2C)}
    while len(vals[0x1B]) < n:
        d = settle.dumpPage(ser, 0, 0x1B, 0x16)
        if not p2.receiverOn(d[0x30]):
            continue
        for r in vals:
            vals[r].append(d[r])
    settle.sessionEnd(ser)
    med = {r: p2.median(v) for r, v in vals.items()}
    hi = p2.median([v >> 8 for v in vals[0x23]])
    lo = p2.median([v & 0xFF for v in vals[0x23]])
    return hi, lo, med[0x1B] >> 8, med[0x1C], med[0x2C]


ser = p2.openRadio()
print("power saving level %d -> %d" % p2.ecoLevel(ser, 0))
mode = settle.modeByte("latch", fm=True)
try:
    hi, lo, rssi, flags, gain = read(ser, mode)
    print("no carrier        : 0x23 hi %3d lo %3d   rssi %3d  flags %04X  gain %04X" % (hi, lo, rssi, flags, gain))
    print("-- carrier offset sweep, txvga %d" % TXVGA)
    for off in range(-30000, 30001, 2500):
        if not stim(off, TXVGA):
            continue
        hi, lo, rssi, flags, gain = read(ser, mode)
        sens.txStop()
        print("%+7d Hz        : 0x23 hi %3d lo %3d   rssi %3d  flags %04X  gain %04X" % (off, hi, lo, rssi, flags, gain))
    print("-- level sweep, carrier at +12.5 kHz")
    for g in (0, 6, 12, 18, 24, 30, 36):
        if not stim(12500, g):
            continue
        hi, lo, rssi, flags, gain = read(ser, mode)
        sens.txStop()
        print("txvga %2d          : 0x23 hi %3d lo %3d   rssi %3d  flags %04X  gain %04X" % (g, hi, lo, rssi, flags, gain))
    print("-- settle after a real retune onto the channel, carrier at +12.5 kHz, txvga %d" % TXVGA)
    stim(12500, TXVGA)
    fA, fB = settle.mhz((F0 - 500_000) / 1e6), settle.mhz(F0 / 1e6)
    samples, retuneUs, readUs = settle.probe(ser, fA, fB, settle.modeByte("latch", fm=True),
                                             nSamples=settle.MAX_SAMPLES, intervalUs=0, reg=0x23)
    sens.txStop()
    final = p2.median([s[1] for s in samples[-30:]])
    print("   final hi byte %d; time (ms): hi byte" % final)
    for i in range(0, len(samples), 8):
        print("   %5.1f ms  %3d %3d" % (samples[i][0] / 1000.0, samples[i][1], samples[i][2]))
finally:
    sens.txStop()
    ser.close()
