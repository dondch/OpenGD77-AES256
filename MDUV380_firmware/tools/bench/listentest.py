"""Bench check of the sweep's listen-on-peak: while parked, is the receiver on the peak?

A modulated carrier is put inside the sweep span. When the sweep parks on it, the RSSI
register is read: on the carrier it reads the carrier's level, at the low edge of the span
(where the old code left the receiver) it reads the noise floor. Then the carrier is
removed and the sweep must resume and keep running.
"""
import sys
import time

import scanbench as sb
from scanbench import sd, settle
import scantest as st
import sweeptest as sw

CARRIER = 433_500_000


def poll(ser, seconds, tag):
    rows = []
    t0 = time.time()
    while time.time() - t0 < seconds:
        state = settle.readState(ser)
        rssi = settle.readReg(ser, 0x1B)
        rows.append((state[5], (rssi >> 8) if rssi is not None else -1))
        time.sleep(0.1)
    parked = [r for s, r in rows if s != 0]
    scanning = [r for s, r in rows if s == 0]
    print("  %-28s parked %3d%% of polls; RSSI while parked: %s; while sweeping: %s"
          % (tag, 100 * len(parked) // max(len(rows), 1),
             ("median %02X (min %02X)" % (sorted(parked)[len(parked) // 2], min(parked))) if parked else "-",
             ("median %02X" % sorted(scanning)[len(scanning) // 2]) if scanning else "-"))
    return parked, scanning


if __name__ == "__main__":
    ser = sb.openRadio()
    try:
        if sd.opMode(ser) != 3:
            sd.key(ser, sw.KEY_HASH, 0x03)
            time.sleep(1.5)
        print("screenOperationMode %d (3 = sweep)" % sd.opMode(ser))
        for enable in (1, 0):
            print("look-aside %s" % ("on" if enable else "off"))
            sw.ba(ser, enable)
            time.sleep(2.0)
            poll(ser, 4.0, "no carrier")
            st.stim([[1000, 2500]])
            st.sens.txStart(CARRIER, 33, "stim.iq")
            time.sleep(2.5)
            poll(ser, 5.0, "carrier on 433.5000")
            print("    ", sb.shot(ser, "listen_%d.png" % enable))
            st.sens.txStop()
            time.sleep(2.5)
            a = sw.ba(ser)
            poll(ser, 4.0, "carrier removed")
            b = sw.ba(ser)
            print("  sweep resumed: %d retunes in the 4 s after the carrier went" % (b["retunes"] - a["retunes"]))
    finally:
        st.sens.txStop()
        ser.close()
