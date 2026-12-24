#!/usr/bin/env python3
"""aes_key_tool.py must report success only when the radio holds the key that was sent."""
import os, sys, types
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
serial = types.ModuleType("serial")
tools = types.ModuleType("serial.tools")
tools.list_ports = types.SimpleNamespace(comports=lambda: [])
serial.tools = tools
sys.modules.update({"serial": serial, "serial.tools": tools})
import aes_key_tool

KEY = bytes(range(1, 33))
GOOD = bytes.fromhex("01ec25")

class Radio:
    def __init__(self, write=b"C", check=b"C\0\7" + GOOD + GOOD + b"\0"):
        self.replies, self.out = {0x80: write, 0x8D: check}, b""
    def __call__(self, *a, **k): return self
    def __enter__(self): return self
    def __exit__(self, *a): return False
    def reset_input_buffer(self): self.out = b""
    def flush(self): pass
    def write(self, p): self.out = self.replies.get(p[1], b"C")
    def read(self, n): return self.out[:n]

def run(radio):
    serial.Serial = radio
    sys.argv = ["aes_key_tool.py", "--key", KEY.hex(), "--port", "fake"]
    try:
        aes_key_tool.main()
    except SystemExit as e:
        return str(e.code)
    return "ok"

aes_key_tool.time.sleep = lambda s: None
bad = 0
for name, radio, want in (
        ("both copies match", Radio(), "ok"),
        ("write refused", Radio(write=b"-"), "NOT written"),
        ("firmware without the check", Radio(check=b"-"), "NOT verified"),
        ("flash differs", Radio(check=b"C\0\7" + b"\1\0\0" + GOOD + b"\0"), "NOT match in flash:"),
        ("slot empty", Radio(check=b"C\0\7" + bytes(7)), "NOT match in flash and RAM")):
    got = run(radio)
    ok = want in got
    print("  %s %s: %s" % ("PASS" if ok else "FAIL", name, got))
    bad += not ok
print("FAILED" if bad else "ALL PASS")
sys.exit(1 if bad else 0)
