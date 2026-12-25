"""Bench tests of the scan-insight features, driven over USB.

  speed     steps and channel coverage per second on an empty range, look-aside off/on
  detect    a modulated carrier on each of three adjacent channels: is it found, off/on
  dead      an unmodulated and then a modulated carrier: is only the first one skipped
"""
import json
import subprocess
import sys
import time

import scanbench as sb
from scanbench import sd, settle

TOOLS = sb.TOOLS
import oobsens as sens  # noqa: E402
from stimhunt import GEN  # noqa: E402

LOW, HIGH = 433_400_000, 433_600_000
NEIGHBOUR, DEAD = 1, 2


def stim(fm):
    subprocess.run(["wsl", "-d", "Ubuntu-24.04", "python3", "-c", GEN,
                    json.dumps({"offset": 0, "fm": fm, "am": None})], check=True)


def scanStart(ser):
    sd.injectFunc(ser, sd.FUNC_START_SCANNING)
    time.sleep(1.0)
    st = settle.readState(ser)
    if not st[6]:
        sys.exit("scan did not start: %r (opMode %d)" % (st, sd.opMode(ser)))


def scanStop(ser):
    if settle.readState(ser)[6]:
        sd.key(ser, sd.KEY_RED)
        time.sleep(0.7)
    if settle.readState(ser)[6]:
        sys.exit("scan still active after RED")


def watch(ser, seconds, interval=0.1):
    """-> (stops, fraction of polls not scanning, last insight)."""
    stops, held, polls = 0, 0, 0
    was = True
    t0 = time.time()
    while time.time() - t0 < seconds:
        _sq, _r, _n, _f, _m, state, active = settle.readState(ser)
        scanning = active and (state == 0)
        if was and not scanning:
            stops += 1
        held += (not scanning)
        polls += 1
        was = scanning
        time.sleep(interval)
    return stops, held / max(polls, 1), sb.insight(ser)


def speed(ser, seconds=15.0):
    print("== speed on an empty range %.3f-%.3f MHz, %.0f s per arm" % (LOW / 1e6, HIGH / 1e6, seconds))
    for label, enable in (("look-aside off", 0), ("look-aside on", NEIGHBOUR), ("look-aside off", 0), ("look-aside on", NEIGHBOUR)):
        sb.insightSet(ser, enable)
        scanStart(ser)
        sb.insightSet(ser, enable)
        settle.setReject(ser, ticks=3, margin=8)        # also zeroes the fast-reject counters
        t0 = time.time()
        stops, held, ins = watch(ser, seconds, 0.25)
        elapsed = time.time() - t0
        _tk, _m, total, rejected = settle.setReject(ser)
        scanStop(ser)
        if enable:
            centres = ins["steps"] - ins["up"] - ins["down"]
            channels = centres * 3 + 0
            print("  %-15s retunes %5d (%.0f/s)  centres %5d  visits up %d down %d  kept %d  -> channels covered %.0f/s  stops %d  floors %d/%d"
                  % (label, ins["steps"], ins["steps"] / elapsed, centres, ins["up"], ins["down"], ins["kept"],
                     channels / elapsed, stops, ins["floorUp"], ins["floorLo"]))
        else:
            print("  %-15s retunes %5d (%.0f/s)  rejected %d  -> channels covered %.0f/s  stops %d"
                  % (label, total, total / elapsed, rejected, total / elapsed, stops))


def detect(ser, txvga, seconds=10.0):
    print("== detection of an FM-modulated carrier (1 kHz tone, 2.5 kHz deviation), txvga %d, %.0f s per cell" % (txvga, seconds))
    stim([[1000, 2500]])
    for f in (433_500_000, 433_512_500, 433_525_000):
        cells = []
        for label, enable in (("off", 0), ("on", NEIGHBOUR)):
            if not sens.txStart(f, txvga, "stim.iq"):
                sys.exit("transmitter did not start")
            sb.insightSet(ser, enable)
            scanStart(ser)
            sb.insightSet(ser, enable)
            stops, held, ins = watch(ser, seconds)
            scanStop(ser)
            sens.txStop()
            cells.append("look-aside %-3s: stops %2d, held %3.0f%% of the time, visits up %d down %d kept %d"
                         % (label, stops, held * 100, ins["up"], ins["down"], ins["kept"]))
        print("  %.4f MHz  %s" % (f / 1e6, "   |   ".join(cells)))
    # control: no carrier at all
    for label, enable in (("off", 0), ("on", NEIGHBOUR)):
        sb.insightSet(ser, enable)
        scanStart(ser)
        sb.insightSet(ser, enable)
        stops, held, ins = watch(ser, seconds)
        scanStop(ser)
        print("  no carrier, look-aside %-3s: stops %d, held %.0f%%, visits up %d down %d" % (label, stops, held * 100, ins["up"], ins["down"]))


def dead(ser, txvga, seconds=14.0):
    print("== dead-carrier skip, carrier on 433.5000 MHz, txvga %d, %.0f s per cell" % (txvga, seconds))
    for what, fm in (("unmodulated", []), ("FM 1 kHz tone, 2.5 kHz deviation", [[1000, 2500]]), ("FM 1 kHz tone, 1 kHz deviation", [[1000, 1000]]), ("FM 100 Hz sub-tone only, 0.6 kHz", [[100, 600]])):
        stim(fm)
        for label, enable in (("off", 0), ("on", DEAD)):
            if not sens.txStart(433_500_000, txvga, "stim.iq"):
                sys.exit("transmitter did not start")
            sb.insightSet(ser, enable)
            scanStart(ser)
            sb.insightSet(ser, enable)
            stops, held, ins = watch(ser, seconds)
            scanStop(ser)
            sens.txStop()
            print("  %-34s skip %-3s: stops %2d, held %3.0f%%, dead skips %d, remembered %d  (last full window: mean %+d peak %+d; rssi %02X)"
                  % (what, label, stops, held * 100, ins["dead"], ins["remembered"], ins["lastMean"], ins["lastPeak"], ins["dRssi"]))


if __name__ == "__main__":
    ser = sb.openRadio()
    try:
        print("scan limits:", sb.scanLimits(ser, LOW, HIGH))
        print("squelch state:", settle.readState(ser))
        for arg in sys.argv[1:]:
            name, _, val = arg.partition(":")
            if name == "speed":
                speed(ser)
            elif name == "detect":
                detect(ser, int(val or 30))
            elif name == "dead":
                dead(ser, int(val or 30))
    finally:
        try:
            scanStop(ser)
        except SystemExit:
            pass
        sens.txStop()
        sb.insightSet(ser, 3)
        ser.close()
