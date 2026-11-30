#!/usr/bin/env python3
"""Load a DMRA AES-256 key into an OpenGD77-AES radio over USB (the CPS serial protocol).

Sends a custom CPS command (C / 0x80 / keyId / 32-byte key) which the AES firmware stores
safely in the codeplug custom-data region via codeplugSetOpenGD77CustomData() and reloads.
Requires this fork's firmware (AES is always built in). Needs pyserial (pip install -r requirements.txt).

  python3 aes_key_tool.py --key <64-hex-chars> [--keyid 1] [--port /dev/ttyACM0]
  python3 aes_key_tool.py --tx-key <id>      # select the key to transmit with (0 = enc TX off)
  python3 aes_key_tool.py --ep-key <10-hex-chars> [--keyid 1]   # Motorola Enhanced Privacy (RC4, 40-bit)
                                             # key into the same slot table (a slot is AES or EP, not both)

NOTE: the exact CPS serial framing/ack is taken from the firmware source; validate against a
real radio before relying on it. The radio enumerates as USB CDC VID:PID 1fc9:0094.
"""
import argparse, sys, time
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
SUB_SET_EP_KEY  = 0x87   # Enhanced Privacy (RC4) key: [keyId][5 key bytes]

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

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--key", help="AES-256 key, 64 hex chars (omit to only set --tx-key)")
    ap.add_argument("--ep-key", dest="epkey", help="Enhanced Privacy (RC4) key, 10 hex chars (40 bits)")
    ap.add_argument("--keyid", type=int, default=1, help="key id / slot (default 1)")
    ap.add_argument("--tx-key", dest="txkey", type=int, default=None,
                    help="select the key id to transmit with (0 = encrypted TX off)")
    ap.add_argument("--port", default=None, help="serial port (auto-detect 1fc9:0094 if omitted)")
    a = ap.parse_args()

    if (a.key is None) and (a.txkey is None) and (a.epkey is None):
        sys.exit("nothing to do: pass --key, --ep-key and/or --tx-key")
    if (a.key is not None) and (a.epkey is not None):
        sys.exit("--key and --ep-key set the same slot: use one per run")
    epkey = None
    if a.epkey is not None:
        epkey = bytes.fromhex(a.epkey.strip())
        if len(epkey) != 5:
            sys.exit("--ep-key must be 10 hex chars (5 bytes), got %d bytes" % len(epkey))
        if not (1 <= a.keyid <= 15):
            sys.exit("keyid must be 1..15")

    key = None
    if a.key is not None:
        key = bytes.fromhex(a.key.strip())
        if len(key) != 32:
            sys.exit("key must be 64 hex chars (32 bytes), got %d bytes" % len(key))
        if not (0 <= a.keyid <= 15):
            sys.exit("keyid must be 0..15")
    if (a.txkey is not None) and not (0 <= a.txkey <= 15):
        sys.exit("--tx-key must be 0..15")

    port = a.port or find_port()
    if not port:
        sys.exit("radio not found (USB 1fc9:0094). Specify --port. Is it connected and in OpenGD77 mode?")
    print("port:", port)

    with serial.Serial(port, 115200, timeout=0.5) as ser:
        send(ser, bytes([CMD, SUB_SHOW_CPS]))                       # show CPS screen
        if key is not None:
            ack = send(ser, bytes([CMD, SUB_SET_AES_KEY, a.keyid]) + key)  # set key
            print("set-key reply:", ack.hex() if ack else "(none)")
        if epkey is not None:
            ack = send(ser, bytes([CMD, SUB_SET_EP_KEY, a.keyid]) + epkey)  # set EP key
            print("set-ep-key reply:", ack.hex() if ack else "(none)")
        if a.txkey is not None:
            ack = send(ser, bytes([CMD, SUB_SET_TX_KEY, a.txkey]))   # select TX key
            print("tx-key reply:", ack.hex() if ack else "(none)")
        send(ser, bytes([CMD, SUB_CLOSE]))                          # close CPS
    if key is not None:
        print("done. Key %d written; verify on the radio / by an encrypted RX test." % a.keyid)
    if epkey is not None:
        print("done. Enhanced Privacy key %d written; verify by an EP receive test." % a.keyid)
    if a.txkey is not None:
        print("done. TX key set to %d (%s)." % (a.txkey, "encrypted TX off" if a.txkey == 0 else "encrypted TX on"))

if __name__ == "__main__":
    main()
