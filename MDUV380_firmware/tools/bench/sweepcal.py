"""In-sweep calibration of the neighbour-meter conversion (narrow span, 12.5 kHz slots).

With the look-aside on, a pass tunes every third slot: slot % 3 == 1 is measured by RSSI,
slot % 3 == 0 by the lower meter of the tune above it, slot % 3 == 2 by the upper meter of
the tune below it. With it off every slot is RSSI. Reading the trace both ways, with a
carrier placed on each kind of slot at several levels, gives the value a meter-derived
slot shows against the value RSSI shows for the same signal.

    python sweepcal.py noise           floor statistics per slot kind, off and on
    python sweepcal.py carrier         carrier level per slot kind, off and on
"""
import statistics as S
import sys
import time

import scanbench as sb
from scanbench import sd, settle
import scantest as st
import sweeptest as sw

LOW = 432_400_000          # first slot of the span centred on 433.400
STEP = 12_500
KIND = {0: "lower meter", 1: "rssi", 2: "upper meter"}


def trace(ser):
    return list(sd.readmem(ser, sd.sym("vfoSweepSamples"), 160))


def ensureSweep(ser):
    if sd.opMode(ser) != 3:
        sd.key(ser, sw.KEY_HASH, 0x03)
        time.sleep(1.5)
    if sd.opMode(ser) != 3:
        sys.exit("not in sweep mode")


def noise(ser):
    for enable in (0, 1):
        sw.ba(ser, enable)
        time.sleep(3.0)
        per = {0: [], 1: [], 2: []}
        for _ in range(25):
            t = trace(ser)
            for slot in range(3, 157):
                per[slot % 3].append(t[slot])
            time.sleep(0.75 if not enable else 0.3)
        info = sw.ba(ser)
        print("look-aside %-3s floors up/lo/rssi %d/%d/%d" % ("on" if enable else "off", info["floorUp"], info["floorLo"], info["floorRssi"]))
        for k in (0, 1, 2):
            v = sorted(per[k])
            print("   slots %% 3 == %d (%-11s): median %5.1f  mean %5.1f  sd %4.2f  p10 %d  p90 %d  p99 %d"
                  % (k, KIND[k] if enable else "rssi", S.median(v), S.mean(v), S.pstdev(v), v[len(v) // 10], v[9 * len(v) // 10], v[99 * len(v) // 100]))


def carrier(ser, levels):
    st.stim([])
    print("txvga slot kind         OFF value   ON value   (ON floor rssi, lift shown ON, lift shown OFF)")
    for g in levels:
        for slot in (87, 88, 89):
            f = LOW + slot * STEP
            vals = {}
            for enable in (0, 1):
                sw.ba(ser, enable)
                if not st.sens.txStart(f, g, "stim.iq"):
                    sys.exit("transmitter did not start")
                time.sleep(2.2)
                got = []
                for _ in range(4):
                    got.append(trace(ser)[slot])
                    time.sleep(0.3)
                info = sw.ba(ser)
                st.sens.txStop()
                time.sleep(1.6)
                vals[enable] = (S.median(got), info["floorRssi"])
            off, on = vals[0][0], vals[1][0]
            print(" %2d   %3d  %-11s   %5.1f       %5.1f      floor %d   on %+5.1f   off %+5.1f"
                  % (g, slot, KIND[slot % 3], off, on, vals[1][1], on - vals[1][1], off - vals[1][1]))


if __name__ == "__main__":
    ser = sb.openRadio()
    try:
        ensureSweep(ser)
        if sys.argv[1] == "noise":
            noise(ser)
        else:
            carrier(ser, [int(v) for v in sys.argv[2].split(",")])
    finally:
        st.sens.txStop()
        sw.ba(ser, 1)
        ser.close()
