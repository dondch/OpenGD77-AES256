"""Bench check of the signal detail screen: for each test signal, read CPS 0xB8 and save
a screenshot of the radio's framebuffer. The carrier frequency is the radio's current
channel, passed on the command line in Hz."""
import json
import os
import subprocess
import sys
import time

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, TOOLS)
import at1846s_probe as p2  # noqa: E402
import oobsens as sens  # noqa: E402
from stimhunt import GEN  # noqa: E402

settle = p2.settle
F0 = int(sys.argv[1])
TXVGA = int(sys.argv[2])
OUT = sys.argv[3]
import scandetect  # noqa: E402,F401  puts the fbmirror folder on the path
import fbmirror  # noqa: E402
CHIRP = os.path.dirname(os.path.abspath(fbmirror.__file__))

STIMULI = [
    ("none", None),
    ("carrier_on_channel", {"offset": 0, "fm": [], "am": None}),
    ("carrier_plus_3kHz", {"offset": 3000, "fm": [], "am": None}),
    ("fm_1kHz_dev_2kHz", {"offset": 0, "fm": [[1000, 2000]], "am": None}),
    ("neighbour_plus_12k5", {"offset": 12500, "fm": [], "am": None}),
    ("neighbour_minus_12k5", {"offset": -12500, "fm": [], "am": None}),
]


def readouts():
    ser = p2.openRadio()
    try:
        rows = []
        for _ in range(7):
            ser.reset_input_buffer()
            ser.write(bytes([ord("C"), 0xB8]))
            ser.flush()
            r = settle.readExact(ser, 11)
            if len(r) == 11 and r[1] == 0xB8 and r[2] == 1:
                rows.append(((r[3] << 8) | r[4], r[5], r[6], r[7], (r[8] << 8) | r[9], r[10]))
            time.sleep(0.05)
        rssi = settle.readReg(ser, 0x1B)
    finally:
        ser.close()
    if not rows:
        return None
    med = [p2.median([row[i] for row in rows]) for i in range(6)]
    return med, rssi


for name, spec in STIMULI:
    if spec is not None:
        subprocess.run(["wsl", "-d", "Ubuntu-24.04", "python3", "-c", GEN, json.dumps(spec)], check=True)
        if not sens.txStart(F0, TXVGA, "stim.iq"):
            print(name, ": transmitter did not start")
            continue
    time.sleep(1.2)
    got = readouts()
    shot = os.path.join(OUT, "sig_%s.bmp" % name)
    subprocess.run([sys.executable, "fbmirror.py", "--save", shot], cwd=CHIRP, capture_output=True)
    sens.txStop()
    if got:
        (ferr, up, lo, mod, gain, lock), rssi = got
        print("%-22s freqErr %5d Hz  upper %3d  lower %3d  mod %02X  gain %04X  lock %d  rssi/noise %04X"
              % (name, ferr, up, lo, mod, gain, lock, rssi))
    else:
        print(name, ": no 0xB8 reply")
