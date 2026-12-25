"""Bench test of the three-slots-per-retune sweep: rate and picture, look-aside off vs on."""
import sys
import time

import scanbench as sb
from scanbench import sd, settle
import scantest as st

KEY_HASH = ord("#")


def ba(ser, enable=None):
    ser.reset_input_buffer()
    ser.write(bytes([ord("C"), 0xBA, 0 if enable is None else 1, enable or 0]))
    ser.flush()
    r = settle.readExact(ser, 22)
    if len(r) < 22 or r[1] != 0xBA:
        raise RuntimeError("no 0xBA reply: %r" % r)
    u32 = lambda o: int.from_bytes(r[o:o + 4], "big")
    return dict(enable=r[3], floorUp=r[4], floorLo=r[5], floorRssi=r[6], retunes=u32(10),
                fromRssi=u32(14), fromMeter=u32(18))


def measure(ser, enable, seconds, shotName):
    ba(ser, enable)
    time.sleep(3.0)                      # let the floors seed and one pass go by
    a = ba(ser)
    t0 = time.time()
    time.sleep(seconds)
    b = ba(ser)
    dt = time.time() - t0
    retunes = (b["retunes"] - a["retunes"]) / dt
    slots = ((b["fromRssi"] + b["fromMeter"]) - (a["fromRssi"] + a["fromMeter"])) / dt
    print("  look-aside %-3s: %5.0f retunes/s, %5.0f slots/s (%.2f slots per retune), from meters %d%%, floors up/lo/rssi %d/%d/%d  -> %s"
          % ("on" if enable else "off", retunes, slots, slots / max(retunes, 1e-9),
             100 * (b["fromMeter"] - a["fromMeter"]) // max(1, (b["fromRssi"] + b["fromMeter"]) - (a["fromRssi"] + a["fromMeter"])),
             b["floorUp"], b["floorLo"], b["floorRssi"], sb.shot(ser, shotName)))
    return slots


if __name__ == "__main__":
    tag = sys.argv[1]
    carrierHz = int(sys.argv[2]) if len(sys.argv) > 2 else 0
    ser = sb.openRadio()
    try:
        if sd.opMode(ser) != 3:
            sd.key(ser, KEY_HASH, 0x03)
            time.sleep(1.5)
        print("screenOperationMode %d (3 = sweep)" % sd.opMode(ser))
        if carrierHz:
            st.stim([[1000, 2500]])
            st.sens.txStart(carrierHz, 30, "stim.iq")
        off = measure(ser, 0, 8.0, "sweep_%s_off.png" % tag)
        on = measure(ser, 1, 8.0, "sweep_%s_on.png" % tag)
        print("  speed-up %.2fx" % (on / off))
    finally:
        st.sens.txStop()
        ser.close()
