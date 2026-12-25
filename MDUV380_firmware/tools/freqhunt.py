"""Which AT1846S register follows the carrier's frequency offset?

Park the receiver on one channel, move an unmodulated HackRF carrier a few kHz either side
of it, and dump the whole of page 0 at each offset. A register that reads out the
demodulator (AFC, frequency error, discriminator DC) changes monotonically with the
offset; level readings do not.
"""
import sys
import time

import at1846s_probe as p2
import oobsens as sens

settle = p2.settle
F0 = 433_502_500
OFFSETS = [-4000, -2500, -1500, -500, 0, 500, 1500, 2500, 4000]
TXVGA = int(sys.argv[1]) if len(sys.argv) > 1 else 30


def snapshot(ser, n=10):
    seen = {}
    for _ in range(n):
        for reg, value in settle.dumpPage(ser, 0).items():
            seen.setdefault(reg, []).append(value)
    return {reg: (p2.median([v >> 8 for v in vals]), p2.median([v & 0xFF for v in vals]),
                  p2.median(vals))
            for reg, vals in seen.items()}


def main():
    ser = p2.openRadio()
    p2.ecoLevel(ser, 0)
    mode = settle.modeByte("latch", fm=True)
    rows = {}
    try:
        settle.sessionBegin(ser, settle.mhz(F0 / 1e6), mode)
        time.sleep(0.3)
        rows["off"] = snapshot(ser)
        settle.sessionEnd(ser)
        for d in OFFSETS:
            if not sens.txStart(F0 + d, TXVGA):
                print("transmitter did not start at %+d" % d)
                continue
            settle.sessionBegin(ser, settle.mhz(F0 / 1e6), mode)
            time.sleep(0.3)
            rows[d] = snapshot(ser)
            settle.sessionEnd(ser)
            sens.txStop()
    finally:
        sens.txStop()
        ser.close()

    keys = ["off"] + [d for d in OFFSETS if d in rows]
    print("offset Hz:      " + "  ".join("%6s" % k for k in keys))
    for reg in range(0x7F):
        for part, name in ((0, "hi"), (1, "lo")):
            vals = [rows[k][reg][part] for k in keys]
            carrier = vals[1:]
            if max(carrier) - min(carrier) >= 3:
                print("0x%02X %s  %s" % (reg, name, "  ".join("%6d" % v for v in vals)))


if __name__ == "__main__":
    main()
