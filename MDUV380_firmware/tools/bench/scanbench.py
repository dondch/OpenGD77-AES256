"""Bench driver for the scan-insight tests. Subcommands are added as the test proceeds."""
import os
import struct
import subprocess
import sys
import time

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
os.environ.setdefault("FW_ELF", "~/at1846s-dump/MDUV380_firmware/build/openuv380-10w.elf")
sys.path.insert(0, TOOLS)
import serial  # noqa: E402
import settle  # noqa: E402
import scandetect as sd  # noqa: E402
import fbmirror  # noqa: E402

OUT = os.environ.get("BENCH_OUT") or os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
os.makedirs(OUT, exist_ok=True)


def shot(ser, name):
    from PIL import Image
    rgb = fbmirror.fb_to_rgb(fbmirror.read_fb(ser))
    im = Image.frombytes("RGB", (160, 128), bytes(rgb)).resize((320, 256))
    path = os.path.join(OUT, name)
    im.save(path)
    return path


def scanLimits(ser, lowHz=0, highHz=0, vfo=0):
    ser.reset_input_buffer()
    ser.write(struct.pack(">BBBII", ord("C"), 0xAF, vfo, lowHz // 10, highHz // 10))
    ser.flush()
    r = settle.readExact(ser, 11)
    return int.from_bytes(r[3:7], "big") * 10, int.from_bytes(r[7:11], "big") * 10


def s8(v):
    return v - 256 if v > 127 else v


def insight(ser, payload=b"\x00"):
    ser.reset_input_buffer()
    ser.write(bytes([ord("C"), 0xB9]) + payload)
    ser.flush()
    r = settle.readExact(ser, 55)
    if len(r) < 55 or r[1] != 0xB9 or r[2] != 2:
        raise RuntimeError("no version-2 0xB9 reply: %r" % r)
    u32 = lambda o: int.from_bytes(r[o:o + 4], "big")
    return dict(enable=r[3], nMargin=r[4], window=(r[5] << 8) | r[6], meanLimit=r[7], peakLimit=r[8],
                expiry=(r[9] << 8) | r[10], floorUp=r[11], floorLo=r[12], lastUp=r[13], lastLo=r[14],
                dRssi=r[15], dMod=r[16], dBase=r[17], dRun=(r[18] << 8) | r[19], samples=r[20],
                curMean=s8(r[21]), curPeak=s8(r[22]), lastMean=s8(r[23]), lastPeak=s8(r[24]),
                remembered=r[25], steps=u32(35), kept=u32(39), up=u32(43), down=u32(47), dead=u32(51))


def insightSet(ser, enable, nMargin=0, window=0, meanLimit=0xFF, peakLimit=0xFF, expiry=0xFFFF):
    return insight(ser, bytes([1, enable, nMargin, (window >> 8) & 0xFF, window & 0xFF, meanLimit,
                               peakLimit, (expiry >> 8) & 0xFF, expiry & 0xFF]))


def openRadio():
    return serial.Serial(settle.findPort(None), 115200, timeout=3.0)


if __name__ == "__main__":
    ser = openRadio()
    try:
        cmd = sys.argv[1]
        if cmd == "state":
            print("VFO mode reached:", sd.intoVfo(ser))
            print("scan limits:", scanLimits(ser))
            print("squelch/rssi/noise/floor/mode/state/active:", settle.readState(ser))
            print("insight:", insight(ser))
            print("opMode:", sd.opMode(ser))
            print(shot(ser, "scan_state.png"))
        elif cmd == "keys":
            for name in sys.argv[2].split(","):
                code, _, flags = name.partition(":")
                sd.key(ser, int(code, 0), int(flags or 0))
                time.sleep(0.35)
            print(shot(ser, "scan_keys.png"))
    finally:
        ser.close()
