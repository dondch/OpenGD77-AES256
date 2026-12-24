"""Carrier-on minus carrier-off RSSI at a list of frequencies, both front ends.

The HackRF plays the unmodulated am0.iq with its LO 250 kHz below the target, the bench
convention, so LO leakage sits far outside the radio's IF. Each transmission lasts only as
long as the two readings need.
"""
import subprocess
import sys
import time

import at1846s_probe as p2

OFFSET = 250_000


def wsl(cmd, timeout=60):
    return subprocess.run(["wsl", "-d", "Ubuntu-24.04", "bash", "-lc", cmd],
                          capture_output=True, text=True, timeout=timeout)


def txStop():
    wsl("pkill -x hackrf_transfer")
    time.sleep(1.2)


def txStart(fHz, txvga, iq="am0.iq"):
    txStop()
    for _ in range(3):
        wsl("cd ~ && setsid nohup hackrf_transfer -t %s -f %d -s 2000000 -x %d -a 0 -R "
            "> /tmp/hrf.log 2>&1 < /dev/null &" % (iq, fHz - OFFSET, txvga))
        time.sleep(3.0)
        r = wsl("pgrep -x hackrf_transfer >/dev/null && grep -c dBfs /tmp/hrf.log")
        if r.stdout.strip().isdigit() and int(r.stdout.strip()) > 0:
            return True
        txStop()
    return False


def read(ser, anchor, f):
    d, r, n = p2.rawTune(ser, anchor, f, settleMs=30, reads=16)
    return d >> 15, p2.median(r), p2.median(n)


def main():
    txvga = int(sys.argv[1])
    freqs = [float(x) for x in sys.argv[2].split(",")]
    ser = p2.openRadio()
    print("txvga %d   columns: lock, rssi off -> on (lift), noise off -> on" % txvga)
    try:
        for f in freqs:
            off = {a: read(ser, a, f) for a in (145.5, 433.5)}
            if not txStart(int(round(f * 1e6)), txvga):
                print("%8.3f  transmitter did not start" % f)
                continue
            on = {a: read(ser, a, f) for a in (145.5, 433.5)}
            txStop()
            cells = []
            for a in (145.5, 433.5):
                cells.append("%s front end: lock %d  rssi %3d -> %3d (%+3d)  noise %2d -> %2d"
                             % ("VHF" if a < 200 else "UHF", on[a][0], off[a][1], on[a][1],
                                on[a][1] - off[a][1], off[a][2], on[a][2]))
            print("%8.3f  %s" % (f, "   |   ".join(cells)))
    finally:
        txStop()
        ser.close()


if __name__ == "__main__":
    main()
