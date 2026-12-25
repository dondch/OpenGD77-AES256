"""Stimulus-response hunt for undocumented AT1846S readings.

One property of the received signal is varied at a time (level, frequency offset and its
sign, an adjacent-channel carrier, FM deviation, FM tone frequency, sub-audio tone, AM
depth) while every register on both pages is dumped. A register that follows the varied
property and nothing else is a readout of it.

    python stimhunt.py GROUP[,GROUP...] [--save out.json]

Groups: level offset adjacent dev tone sub am
"""
import argparse
import json
import subprocess
import time

import at1846s_probe as p2
import oobsens as sens

settle = p2.settle
F0 = 433_502_500
TXVGA = 30

# (label, txvga, carrier offset Hz, [(fm tone Hz, deviation Hz), ...], (am tone Hz, depth))
GROUPS = {
    "level": [("txvga %d" % g, g, 0, [], None) for g in (6, 12, 18, 24, 30, 36)],
    "offset": [("%+d Hz" % d, TXVGA, d, [], None) for d in (-3000, -2000, -1000, 1000, 2000, 3000)],
    "adjacent": [("%+d Hz" % d, TXVGA, d, [], None) for d in (-25000, -12500, -6250, 6250, 12500, 25000)],
    "dev": [("1 kHz tone, dev %d" % v, TXVGA, 0, [(1000, v)], None) for v in (0, 500, 1000, 2000, 3000, 4000)],
    "tone": [("%d Hz tone, dev 2500" % f, TXVGA, 0, [(f, 2500)], None) for f in (300, 600, 1000, 1500, 2000, 3000)],
    "sub": [("%.1f Hz sub-audio, dev 600" % f, TXVGA, 0, [(f, 600)], None) for f in (67.0, 100.0, 136.5, 179.9, 225.5)],
    "am": [("AM 1 kHz, depth %.1f" % m, TXVGA, 0, [], (1000, m)) for m in (0.0, 0.3, 0.6, 0.9)],
}

GEN = r'''
import sys, json, os, numpy as np
FS, OFFSET, PEAK, DUR = 2000000, 250000, 120.0, 2
spec = json.loads(sys.argv[1])
t = np.arange(FS * DUR, dtype=np.float64) / FS
phase = 2 * np.pi * (OFFSET + spec["offset"]) * t
for f, dev in spec["fm"]:
    phase -= (dev / f) * np.cos(2 * np.pi * f * t)
env = np.ones_like(t)
if spec["am"]:
    f, m = spec["am"]
    env = (1 + m * np.sin(2 * np.pi * f * t)) / (1 + m)
z = PEAK * env * np.exp(1j * phase)
iq = np.empty(2 * len(t), dtype=np.int8); iq[0::2] = np.round(z.real); iq[1::2] = np.round(z.imag)
iq.tofile(os.path.expanduser("~/stim.iq"))
'''


DISCARDED = [0]


def snapshot(ser, n=8):
    """n dumps of both pages. A dump taken with the receiver off is thrown away and
    counted, never averaged in: its registers read their reset values."""
    seen = {}
    good = 0
    while good < n:
        page0 = settle.dumpPage(ser, 0, 0, 0x7F)
        page1 = settle.dumpPage(ser, 1, 0, 0x1E)
        after = settle.dumpPage(ser, 0, 0x30, 1)
        if not (p2.receiverOn(page0[0x30]) and p2.receiverOn(after[0x30])):
            DISCARDED[0] += 1
            if DISCARDED[0] > 50:
                raise SystemExit("receiver keeps reading off -- is power saving really disabled?")
            continue
        good += 1
        for page, dump in ((0, page0), (1, page1)):
            for reg, value in dump.items():
                seen.setdefault("%d:%02X" % (page, reg), []).append(value)
    return {k: (p2.median(v), min(v), max(v)) for k, v in seen.items()}


def run(group, ser):
    mode = settle.modeByte("latch", fm=True)
    rows = []
    for label, txvga, offset, fm, am in GROUPS[group]:
        subprocess.run(["wsl", "-d", "Ubuntu-24.04", "python3", "-c", GEN,
                        json.dumps({"offset": offset, "fm": fm, "am": am})], check=True)
        if not sens.txStart(F0, txvga, "stim.iq"):
            print("transmitter did not start for", label)
            continue
        settle.sessionBegin(ser, settle.mhz(F0 / 1e6), mode)
        time.sleep(0.5)
        rows.append((label, snapshot(ser)))
        settle.sessionEnd(ser)
        sens.txStop()
    return rows


def report(group, rows):
    print("\n=== %s: %s" % (group, " | ".join(label for label, _ in rows)))
    for key in sorted(rows[0][1], key=lambda k: (k[0], int(k[2:], 16))):
        meds = [snap[key][0] for _, snap in rows]
        jitter = p2.median([snap[key][2] - snap[key][1] for _, snap in rows])
        if (max(meds) - min(meds)) > (2 * jitter + 2):
            print("  %s  %s   (jitter %d)" % (key, " ".join("%04X" % m for m in meds), jitter))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("groups")
    ap.add_argument("--save")
    args = ap.parse_args()
    ser = p2.openRadio()
    print("power saving level %d -> %d" % p2.ecoLevel(ser, 0))
    out = {}
    try:
        for group in args.groups.split(","):
            rows = run(group, ser)
            out[group] = rows
            if rows:
                report(group, rows)
    finally:
        sens.txStop()
        print("power saving level at end: %d; dumps discarded with the receiver off: %d"
              % (p2.ecoLevel(ser)[1], DISCARDED[0]))
        ser.close()
    if args.save:
        with open(args.save, "w") as fh:
            json.dump(out, fh)


if __name__ == "__main__":
    main()
