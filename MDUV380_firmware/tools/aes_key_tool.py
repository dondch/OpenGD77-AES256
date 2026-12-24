#!/usr/bin/env python3
"""Load a DMRA AES-256 key into an OpenGD77-AES radio over USB (the CPS serial protocol).

Sends a custom CPS command (C / 0x80 / keyId / 32-byte key) which the AES firmware stores
safely in the codeplug custom-data region via codeplugSetOpenGD77CustomData() and reloads.
Requires this fork's firmware (AES is always built in). Needs pyserial (pip install -r requirements.txt).

  python3 aes_key_tool.py --key <64-hex-chars> [--keyid 1] [--port /dev/ttyACM0]
  python3 aes_key_tool.py --tx-key <id>      # select the key to transmit with (0 = enc TX off)

After writing a key the tool asks the radio for a check of the slot (16 bits of a CRC-32 over the key,
never the key itself) and compares it with the key sent, for both the flash copy, which survives a
reboot, and the RAM copy, which is the one in use. The exit status is 0 only when both match.

The radio enumerates as USB CDC VID:PID 1fc9:0094.
"""
import argparse, sys, time, zlib
try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.exit("pyserial required: pip install -r requirements.txt")

AES_VID, AES_PID = 0x1FC9, 0x0094
CMD = ord('C')
SUB_SHOW_CPS = 0
SUB_CLOSE    = 5
SUB_SET_AES_KEY = 0x80   # added by this fork's firmware (cpsHandleCommand)
SUB_SET_TX_KEY  = 0x81   # select active TX key id (0 = encrypted TX disabled)
SUB_KEY_CHECK   = 0x8D   # check values of a slot

def find_port():
    for p in list_ports.comports():
        if (p.vid == AES_VID) and (p.pid == AES_PID):
            return p.device
    return None

def send(ser, payload, read=64, wait=0.1):
    ser.reset_input_buffer()
    ser.write(payload)
    ser.flush()
    time.sleep(wait)
    return ser.read(read)

def verify_key(ser, keyid, key):
    """Compare what the radio holds in slot keyid with key. Returns the problem, or None when it matches."""
    r = send(ser, bytes([CMD, SUB_KEY_CHECK, keyid]), read=10)
    if len(r) < 10 or r[0] != CMD:
        return "key %d written but NOT verified: this firmware has no key check, update it" % keyid
    want = bytes([1]) + (zlib.crc32(key) & 0xFFFF).to_bytes(2, "big")
    bad = [name for name, got in (("flash", r[3:6]), ("RAM", r[6:9])) if got != want]
    if bad:
        return "key %d does NOT match in %s: write it again" % (keyid, " and ".join(bad))
    return None

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--key", help="AES-256 key, 64 hex chars (omit to only set --tx-key)")
    ap.add_argument("--keyid", type=int, default=1, help="key id / slot (default 1)")
    ap.add_argument("--tx-key", dest="txkey", type=int, default=None,
                    help="select the key id to transmit with (0 = encrypted TX off)")
    ap.add_argument("--port", default=None, help="serial port (auto-detect 1fc9:0094 if omitted)")
    a = ap.parse_args()

    if (a.key is None) and (a.txkey is None):
        sys.exit("nothing to do: pass --key and/or --tx-key")

    key = None
    if a.key is not None:
        key = bytes.fromhex(a.key.strip())
        if len(key) != 32:
            sys.exit("key must be 64 hex chars (32 bytes), got %d bytes" % len(key))
        if not (1 <= a.keyid <= 15):
            sys.exit("keyid must be 1..15 (0 means 'no key')")
    if (a.txkey is not None) and not (0 <= a.txkey <= 15):
        sys.exit("--tx-key must be 0..15")

    port = a.port or find_port()
    if not port:
        sys.exit("radio not found (USB 1fc9:0094). Specify --port. Is it connected and in OpenGD77 mode?")
    print("port:", port)

    # The firmware answers the command byte when it stored the value and '-' when it did not.
    failed = []
    with serial.Serial(port, 115200, timeout=0.5) as ser:
        send(ser, bytes([CMD, SUB_SHOW_CPS]))                       # show CPS screen
        if key is not None:
            ack = send(ser, bytes([CMD, SUB_SET_AES_KEY, a.keyid]) + key, wait=0.5)  # set key
            if ack[:1] != bytes([CMD]):
                failed.append("key %d NOT written (reply %s)" % (a.keyid, ack.hex() if ack else "none"))
            else:
                problem = verify_key(ser, a.keyid, key)
                if problem:
                    failed.append(problem)
        if a.txkey is not None:
            ack = send(ser, bytes([CMD, SUB_SET_TX_KEY, a.txkey]), wait=0.5)   # select TX key
            if ack[:1] != bytes([CMD]):
                failed.append("TX key NOT set (reply %s)" % (ack.hex() if ack else "none"))
        send(ser, bytes([CMD, SUB_CLOSE]))                          # close CPS
    if failed:
        sys.exit("FAILED: " + "; ".join(failed))
    if key is not None:
        print("done. Key %d written and verified (flash and RAM)." % a.keyid)
    if a.txkey is not None:
        print("done. TX key set to %d (%s)." % (a.txkey, "encrypted TX off" if a.txkey == 0 else "encrypted TX on"))

if __name__ == "__main__":
    main()
