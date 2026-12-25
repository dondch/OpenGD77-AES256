#!/usr/bin/env python3
"""Host side of the AT1846S exploration commands (needs an ENABLE_SPECTRUM build).

  CPS 0xB3  rawTune    tune to any frequency, in or out of band, and read the PLL lock
                       flag (0x0D bit 15) plus rssi/noise. Receive only.
  CPS 0xB4  pageWrite  write one register on a given 0x7F page.
  CPS 0xB5  adc        sample MCU pin PC3, where OpenRTX reads the receiver baseband.
  CPS 0xB7  ecoLevel   receive power saving off for the session (do this before any survey).

The page dump (CPS 0xB2) lives in settle.py as `settle.py pages`.

Run as a script it maps PLL lock and received level across a frequency range with each
front end selected:

    python at1846s_probe.py --start 60 --stop 640 --save lockmap.json

Results of the 2026-12-24 bench run are recorded in the project notes: lock on 128-178,
191-272 and 382-545 MHz; no receiver baseband on PC3 without the OpenRTX wire mod.
"""
import argparse
import json
import os
import struct
import sys

import serial

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import settle

VHF_ANCHOR_MHZ, UHF_ANCHOR_MHZ = 145.5, 433.5


def openRadio(port=None):
    return serial.Serial(settle.findPort(port), 115200, timeout=3.0)


def ecoLevel(ser, level=0xFF):
    """Set the receive power-saving level for this power cycle (0 = receiver always on);
    0xFF only reports. -> (level before, level now). The stored setting is untouched.

    With power saving active the firmware powers the AT1846S down between listens, and a
    register dump taken then reads every register at its reset value."""
    ser.reset_input_buffer()
    ser.write(struct.pack(">BBB", ord("C"), 0xB7, level))
    ser.flush()
    r = settle.readExact(ser, 4)
    if len(r) < 4 or r[1] != 0xB7:
        raise RuntimeError("no 0xB7 reply: %r" % r)
    return r[2], r[3]


def receiverOn(reg30):
    return bool(reg30 & 0x0020)


def rawTune(ser, anchorMHz, fMHz, settleMs=25, reads=8):
    """-> (reg0D, [rssi...], [noise...]). The anchor selects the front end and must be a
    frequency the radio accepts; fMHz is latched with no band check."""
    ser.reset_input_buffer()
    ser.write(struct.pack(">BBIIBB", ord("C"), 0xB3, int(round(anchorMHz * 1e5)),
                          int(round(fMHz * 1e5)), settleMs, reads))
    ser.flush()
    head = settle.readExact(ser, 5)
    if len(head) < 5 or head[1] != 0xB3:
        raise RuntimeError("no 0xB3 reply: %r" % head)
    body = settle.readExact(ser, head[2] * 2)
    return (head[3] << 8) | head[4], list(body[0::2]), list(body[1::2])


def pageWrite(ser, page, reg, value):
    ser.reset_input_buffer()
    ser.write(struct.pack(">BBBBBB", ord("C"), 0xB4, page, reg, (value >> 8) & 0xFF, value & 0xFF))
    ser.flush()
    r = settle.readExact(ser, 3)
    return len(r) == 3 and r[2] == 1


def adc(ser, count=760, intervalUs=42):
    ser.reset_input_buffer()
    ser.write(struct.pack(">BBHH", ord("C"), 0xB5, count, intervalUs))
    ser.flush()
    head = settle.readExact(ser, 4)
    if len(head) < 4 or head[1] != 0xB5:
        raise RuntimeError("no 0xB5 reply: %r" % head)
    n = (head[2] << 8) | head[3]
    body = settle.readExact(ser, n * 2)
    return [(body[i * 2] << 8) | body[i * 2 + 1] for i in range(len(body) // 2)]


def median(xs):
    s = sorted(xs)
    return s[len(s) // 2]


def lockRanges(rows):
    ranges, start = [], None
    for f, reg0D, _rssi, _noise in rows:
        locked = bool(reg0D >> 15)
        if locked and start is None:
            start = f
        if not locked and start is not None:
            ranges.append((start, f - 1))
            start = None
    if start is not None:
        ranges.append((start, rows[-1][0]))
    return ranges


def main():
    ap = argparse.ArgumentParser(description="map AT1846S PLL lock and level vs frequency")
    ap.add_argument("--start", type=int, default=60, help="MHz")
    ap.add_argument("--stop", type=int, default=640, help="MHz")
    ap.add_argument("--port")
    ap.add_argument("--save", help="write every point to this JSON file")
    args = ap.parse_args()

    ser = openRadio(args.port)
    out = {}
    try:
        for anchor in (VHF_ANCHOR_MHZ, UHF_ANCHOR_MHZ):
            rows = []
            for f in range(args.start, args.stop + 1):
                reg0D, rssi, noise = rawTune(ser, anchor, float(f), settleMs=22, reads=4)
                rows.append((f, reg0D, median(rssi), median(noise)))
            out[str(anchor)] = rows
            print("front end set for %.1f MHz: lock ranges %s" % (anchor, lockRanges(rows)))
    finally:
        ser.close()

    if args.save:
        with open(args.save, "w") as fh:
            json.dump(out, fh)
        print("wrote %s" % args.save)


if __name__ == "__main__":
    main()
