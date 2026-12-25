#!/usr/bin/env python3
"""Host side of CPS 0xB9: the scan's neighbour look-aside and dead-carrier skip
(needs a build with ENABLE_SCAN_INSIGHT and ENABLE_SPECTRUM).

    python scaninsight.py                         read settings, live values and counters
    python scaninsight.py --watch 0.5             the same, repeated
    python scaninsight.py set --enable both --neighbour-margin 8 --window 1500 --dead-margin 2
    python scaninsight.py set --enable neighbour  dead-carrier skip off, margins unchanged
    python scaninsight.py table 0x3F:0xA2 0x45:0x98

`set` also zeroes the counters and makes the running scan relearn its meter floors and
forget its dead carriers, so the counters that follow belong to one setting. `table`
replaces the map from RSSI register value to the unmodulated modulation reading (1 to 4
points, RSSI rising). Outside the table the firmware never calls a carrier dead. Nothing
is stored on the radio: a power cycle restores the defaults.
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
REPLY_LEN = 45
ENABLE_BITS = {"off": 0, "neighbour": 1, "dead": 2, "both": 3}
TABLE_POINTS = 4


def decode(r):
    if len(r) < REPLY_LEN or r[1] != CMD:
        sys.exit("no 0xB9 reply (ENABLE_SCAN_INSIGHT + ENABLE_SPECTRUM build?): %s" % r.hex())
    n = r[16]
    stepsTotal, keptCentre, up, down, deadSkips = struct.unpack_from(">5I", r, 25)
    return {
        "enable": r[2],
        "neighbourMargin": r[3],
        "deadWindowMs": (r[4] << 8) | r[5],
        "deadMargin": r[6],
        "floorUpper": r[7],
        "floorLower": r[8],
        "lastUpper": r[9],
        "lastLower": r[10],
        "lastRssi": r[11],
        "lastModulation": r[12],
        "lastBaseline": r[13],
        "deadRunMs": (r[14] << 8) | r[15],
        "table": [(r[17 + i * 2], r[18 + i * 2]) for i in range(n)],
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


def setParams(ser, enable, neighbourMargin=0, deadWindowMs=0, deadMargin=0xFF):
    """0 / 0 / 0xFF keep the neighbour margin, window and dead margin as they are."""
    return request(ser, struct.pack(">BBBHB", 1, enable, neighbourMargin, deadWindowMs, deadMargin))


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
    print("dead carrier      window %d ms  margin %d  table %s"
          % (s["deadWindowMs"], s["deadMargin"],
             " ".join("0x%02X:0x%02X" % p for p in s["table"])))
    print("  last sample     rssi 0x%02X  modulation 0x%02X  baseline %s  unmodulated for %d ms"
          % (s["lastRssi"], s["lastModulation"],
             ("0x%02X" % s["lastBaseline"]) if s["lastBaseline"] else "none (rssi outside table)",
             s["deadRunMs"]))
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
    ps.add_argument("--dead-margin", type=int, default=0xFF, help="counts above the baseline, 0..254")
    pt = sub.add_parser("table")
    pt.add_argument("points", nargs="+", type=parsePoint, metavar="RSSI:BASELINE")
    args = ap.parse_args()

    with serial.Serial(settle.findPort(args.port), 115200, timeout=3.0) as ser:
        if args.cmd == "set":
            enable = read(ser)["enable"] if args.enable is None else ENABLE_BITS[args.enable]
            state = setParams(ser, enable, args.neighbour_margin, args.window, args.dead_margin)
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
