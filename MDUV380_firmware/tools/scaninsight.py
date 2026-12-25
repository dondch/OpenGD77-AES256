#!/usr/bin/env python3
"""Host side of CPS 0xB9: the scan's neighbour look-aside and dead-carrier skip
(needs a build with ENABLE_SCAN_INSIGHT and ENABLE_SPECTRUM).

    python scaninsight.py                         read settings, live values and counters
    python scaninsight.py --watch 0.5             the same, repeated
    python scaninsight.py set --enable both --neighbour-margin 8 --window 2000 --mean-limit 7 --peak-limit 13 --expiry 120
    python scaninsight.py set --enable neighbour  dead-carrier skip off, margins unchanged
    python scaninsight.py table 0x3F:0xA2 0x45:0x98

`set` also zeroes the counters and makes the running scan relearn its meter floors and
forget its dead carriers, so the counters that follow belong to one setting. `table`
replaces the map from RSSI register value to the unmodulated modulation reading (1 to 4
points, RSSI rising). Outside the table the firmware never calls a carrier dead. Nothing
is stored on the radio: a power cycle restores the defaults.

A carrier is called dead at the end of a window in which no sample lifted more than the
peak limit over the baseline and the mean lift was at or under the mean limit. It is then
skipped for `--expiry` seconds (0 = until the scan ends).
"""
import argparse
import os
import struct
import sys
import time

import serial

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import settle

CMD = 0xB9
REPLY_LEN = 55
LAYOUT = 2
ENABLE_BITS = {"off": 0, "neighbour": 1, "dead": 2, "both": 3}
TABLE_POINTS = 4


def decode(r):
    if len(r) < REPLY_LEN or r[1] != CMD:
        sys.exit("no 0xB9 reply (ENABLE_SCAN_INSIGHT + ENABLE_SPECTRUM build?): %s" % r.hex())
    if r[2] != LAYOUT:
        sys.exit("0xB9 reply layout %d, this tool reads layout %d: firmware and tool differ" % (r[2], LAYOUT))
    n = r[26]
    windowMean, windowPeak, lastMean, lastPeak = struct.unpack_from(">4b", r, 21)
    stepsTotal, keptCentre, up, down, deadSkips = struct.unpack_from(">5I", r, 35)
    return {
        "enable": r[3],
        "neighbourMargin": r[4],
        "deadWindowMs": (r[5] << 8) | r[6],
        "deadMeanLimit": r[7],
        "deadPeakLimit": r[8],
        "deadExpiryS": (r[9] << 8) | r[10],
        "floorUpper": r[11],
        "floorLower": r[12],
        "lastUpper": r[13],
        "lastLower": r[14],
        "lastRssi": r[15],
        "lastModulation": r[16],
        "lastBaseline": r[17],
        "windowMs": (r[18] << 8) | r[19],
        "windowSamples": r[20],
        "windowMean": windowMean,
        "windowPeak": windowPeak,
        "lastWindowMean": lastMean,
        "lastWindowPeak": lastPeak,
        "remembered": r[25],
        "table": [(r[27 + i * 2], r[28 + i * 2]) for i in range(n)],
        "stepsTotal": stepsTotal,
        "keptCentre": keptCentre,
        "divertsUp": up,
        "divertsDown": down,
        "deadSkips": deadSkips,
    }


def request(ser, payload):
    ser.reset_input_buffer()
    ser.write(struct.pack(">BB", ord("C"), CMD) + payload)
    ser.flush()
    return decode(settle.readExact(ser, REPLY_LEN))


def read(ser):
    return request(ser, bytes([0]))


def setParams(ser, enable, neighbourMargin=0, deadWindowMs=0, meanLimit=0xFF, peakLimit=0xFF, expiryS=0xFFFF):
    """0 / 0 / 0xFF / 0xFF / 0xFFFF keep the neighbour margin, window, mean limit, peak
    limit and expiry as they are."""
    return request(ser, struct.pack(">BBBHBBH", 1, enable, neighbourMargin, deadWindowMs,
                                    meanLimit, peakLimit, expiryS))


def setTable(ser, points):
    body = bytes([2, len(points)]) + b"".join(bytes(p) for p in points)
    return request(ser, body)


def show(s):
    names = [k for k, v in ENABLE_BITS.items() if v == s["enable"]]
    visits = s["divertsUp"] + s["divertsDown"]
    centres = s["stepsTotal"] - visits
    print("enable            %s" % names[0])
    print("neighbour margin  %d        floors  upper %d  lower %d   last  upper %d  lower %d"
          % (s["neighbourMargin"], s["floorUpper"], s["floorLower"], s["lastUpper"], s["lastLower"]))
    print("dead carrier      window %d ms  mean limit %d  peak limit %d  expiry %s  table %s"
          % (s["deadWindowMs"], s["deadMeanLimit"], s["deadPeakLimit"],
             ("%d s" % s["deadExpiryS"]) if s["deadExpiryS"] else "never",
             " ".join("0x%02X:0x%02X" % p for p in s["table"])))
    print("  last sample     rssi 0x%02X  modulation 0x%02X  baseline %s"
          % (s["lastRssi"], s["lastModulation"],
             ("0x%02X" % s["lastBaseline"]) if s["lastBaseline"] else "none (rssi outside table)"))
    print("  this window     %d ms, %d samples, mean lift %+d, peak %+d"
          % (s["windowMs"], s["windowSamples"], s["windowMean"], s["windowPeak"]))
    print("  last full one   mean lift %+d, peak %+d      remembered now  %d"
          % (s["lastWindowMean"], s["lastWindowPeak"], s["remembered"]))
    print("steps             %d  (centres %d, kept for a dwell %d, visits up %d, down %d)"
          % (s["stepsTotal"], centres, s["keptCentre"], s["divertsUp"], s["divertsDown"]))
    print("dead-carrier skips  %d" % s["deadSkips"])


def parsePoint(text):
    rssi, baseline = (int(v, 0) for v in text.split(":"))
    if not (0 <= rssi <= 255 and 0 <= baseline <= 255):
        raise argparse.ArgumentTypeError("out of range: %s" % text)
    return rssi, baseline


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    ap.add_argument("--watch", type=float, metavar="SECONDS", help="repeat the read at this interval")
    sub = ap.add_subparsers(dest="cmd")
    ps = sub.add_parser("set")
    ps.add_argument("--enable", choices=sorted(ENABLE_BITS), help="default: leave as is")
    ps.add_argument("--neighbour-margin", type=int, default=0, help="counts above the meter floor, 1..255")
    ps.add_argument("--window", type=int, default=0, help="dead-carrier window, ms, 1..65535")
    ps.add_argument("--mean-limit", type=int, default=0xFF, help="highest mean lift of a dead window, 0..254")
    ps.add_argument("--peak-limit", type=int, default=0xFF, help="a sample lifting more than this restarts the window, 0..254")
    ps.add_argument("--expiry", type=int, default=0xFFFF, help="seconds a dead carrier stays skipped, 0 = until the scan ends")
    pt = sub.add_parser("table")
    pt.add_argument("points", nargs="+", type=parsePoint, metavar="RSSI:BASELINE")
    args = ap.parse_args()

    with serial.Serial(settle.findPort(args.port), 115200, timeout=3.0) as ser:
        if args.cmd == "set":
            enable = read(ser)["enable"] if args.enable is None else ENABLE_BITS[args.enable]
            state = setParams(ser, enable, args.neighbour_margin, args.window,
                              args.mean_limit, args.peak_limit, args.expiry)
        elif args.cmd == "table":
            if len(args.points) > TABLE_POINTS or any(b[0] <= a[0] for a, b in zip(args.points, args.points[1:])):
                sys.exit("1 to %d points, RSSI strictly rising" % TABLE_POINTS)
            state = setTable(ser, args.points)
            if state["table"] != args.points:
                sys.exit("radio kept its table: %r" % state["table"])
        else:
            state = read(ser)
        show(state)

        while args.watch:
            time.sleep(args.watch)
            print()
            show(read(ser))


if __name__ == "__main__":
    main()
