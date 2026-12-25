#!/usr/bin/env python3
"""Host side of CPS 0xBA: the VFO sweep's three slots per retune
(needs a build with ENABLE_SCAN_INSIGHT and ENABLE_SPECTRUM).

    python sweepinsight.py                  read the switch, the floors and the counters
    python sweepinsight.py --watch 1        the same, repeated, with rates since the last read
    python sweepinsight.py set --enable on  three slots per retune where the sweep measures every 12.5 kHz
    python sweepinsight.py set --enable off every slot gets its own retune, as without the feature

`set` also zeroes the counters and makes the sweep relearn its floors, so the counters
that follow belong to one setting. Nothing is stored on the radio: a power cycle restores
the default, on.

With the look-aside on, at the 12.5 kHz step or the 20 MHz span, the counters show close
to three slots per retune (160 slots take 54 retunes, 1600 take 534). At any other step
they show one. Slots per second is the figure to compare between on and off.

A slot filled from a meter is drawn at
    centre RSSI floor + (meter reading - that meter's floor) * SWEEP_INSIGHT_LIFT_NUM / DEN
(scaninsight.h). The floors and the last readings are printed so that the slope can be
checked against a carrier of known in-channel lift.
"""
import argparse
import os
import struct
import sys
import time

import serial

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import settle

CMD = 0xBA
REPLY_LEN = 22
LAYOUT = 1


def decode(r):
    if len(r) < REPLY_LEN or r[1] != CMD:
        sys.exit("no 0xBA reply (ENABLE_SCAN_INSIGHT + ENABLE_SPECTRUM build?): %s" % r.hex())
    if r[2] != LAYOUT:
        sys.exit("0xBA reply layout %d, this tool reads layout %d: firmware and tool differ" % (r[2], LAYOUT))
    retunes, centre, neighbour = struct.unpack_from(">3I", r, 10)
    return {
        "enable": r[3],
        "floorUpper": r[4],
        "floorLower": r[5],
        "floorRssi": r[6],
        "lastUpper": r[7],
        "lastLower": r[8],
        "lastRssi": r[9],
        "retunes": retunes,
        "slotsCentre": centre,
        "slotsNeighbour": neighbour,
    }


def request(ser, payload):
    ser.reset_input_buffer()
    ser.write(struct.pack(">BB", ord("C"), CMD) + payload)
    ser.flush()
    return decode(settle.readExact(ser, REPLY_LEN))


def read(ser):
    return request(ser, bytes([0]))


def setEnable(ser, enable):
    state = request(ser, bytes([1, 1 if enable else 0]))
    if state["enable"] != (1 if enable else 0):
        sys.exit("radio did not take the setting: enable reads %d" % state["enable"])
    return state


def show(s, previous=None, seconds=None):
    slots = s["slotsCentre"] + s["slotsNeighbour"]
    print("look-aside   %s" % ("on" if s["enable"] else "off"))
    print("floors       upper %d  lower %d  rssi %d      last  upper %d  lower %d  rssi %d"
          % (s["floorUpper"], s["floorLower"], s["floorRssi"], s["lastUpper"], s["lastLower"], s["lastRssi"]))
    print("retunes      %d   slots %d  (from rssi %d, from a meter %d)   slots per retune %s"
          % (s["retunes"], slots, s["slotsCentre"], s["slotsNeighbour"],
             ("%.2f" % (slots / s["retunes"])) if s["retunes"] else "-"))
    if previous is not None and seconds:
        dRetunes = s["retunes"] - previous["retunes"]
        dSlots = slots - (previous["slotsCentre"] + previous["slotsNeighbour"])
        if dRetunes >= 0 and dSlots >= 0:
            print("rate         %.0f retunes/s   %.0f slots/s" % (dRetunes / seconds, dSlots / seconds))
        else:
            print("rate         counters were reset since the last read")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    ap.add_argument("--watch", type=float, metavar="SECONDS", help="repeat the read at this interval")
    sub = ap.add_subparsers(dest="cmd")
    ps = sub.add_parser("set")
    ps.add_argument("--enable", choices=["on", "off"], required=True)
    args = ap.parse_args()

    with serial.Serial(settle.findPort(args.port), 115200, timeout=3.0) as ser:
        state = setEnable(ser, args.enable == "on") if args.cmd == "set" else read(ser)
        show(state)

        while args.watch:
            started = time.monotonic()
            time.sleep(args.watch)
            previous, state = state, read(ser)
            print()
            show(state, previous, time.monotonic() - started)


if __name__ == "__main__":
    main()
