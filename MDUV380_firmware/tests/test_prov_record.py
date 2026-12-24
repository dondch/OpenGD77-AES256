#!/usr/bin/env python3
"""prov_packet.channel_record() must lay a channel out as the firmware's CodeplugChannel_t: the slave
writes the 56 bytes to the codeplug as they are. Offsets come from codeplug.h, not from the tool."""
import os, re, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import prov_packet as pp

src = open(os.path.join(HERE, "..", "application", "include", "functions", "codeplug.h"), encoding="utf-8").read()
body = re.search(r"typedef struct\s*\{([^{}]*)\}\s*CodeplugChannel_t;", src).group(1)
SIZE = {"char": 1, "uint8_t": 1, "uint16_t": 2, "uint32_t": 4, "int": 4}
off, pos = {}, 0
for line in body.splitlines():
    m = re.match(r"\s*(char|uint8_t|uint16_t|uint32_t|int)\s+(\w+)(?:\[(\d+)\])?\s*;", line)
    if m:
        size = SIZE[m.group(1)]
        pos = (pos + size - 1) // size * size
        off[m.group(2)] = pos
        pos += size * int(m.group(3) or 1)

rec = pp.channel_record("T", 446006250, 446106250, color_code=7, timeslot=2, contact=0x0123, rx_group=9, power=3,
                        tot=4, bandwidth_25k=True, rx_only=True, rx_tone=88.5, tx_tone=100.0, squelch=5, encrypt=6)
u16 = lambda f: struct.unpack_from("<H", rec, off[f])[0]
u32 = lambda f: struct.unpack_from("<I", rec, off[f])[0]
got = {"len": len(rec), "end": off["NOT_IN_CODEPLUG_flag"], "rxFreq": u32("rxFreq"), "txFreq": u32("txFreq"),
       "rxTone": u16("rxTone"), "txTone": u16("txTone"), "contact": u16("contact")}
want = {"len": 56, "end": 56, "rxFreq": 0x44600625, "txFreq": 0x44610625, "rxTone": 0x0885, "txTone": 0x1000,
        "contact": 0x0123}
for f, v in (("chMode", 1), ("libreDMR_Power", 3), ("tot", 4), ("LibreDMR_flag1", 0), ("encrypt", 6), ("rxGroupList", 9),
             ("txColor", 7), ("flag2", 0x40), ("flag4", 0x06), ("sql", 5)):
    got[f], want[f] = rec[off[f]], v
bad = [f for f in want if got[f] != want[f]]
for f in bad:
    print("  FAIL %s: got %#x, want %#x" % (f, got[f], want[f]))
text = pp.describe_body(pp.item_channel(5, rec))
if "cc 7 ts 2 contact 291" not in text:
    bad.append("describe"); print("  FAIL describe_body:", text)
print("FAILED" if bad else "ALL PASS")
sys.exit(1 if bad else 0)
