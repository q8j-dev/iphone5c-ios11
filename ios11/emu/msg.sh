#!/bin/sh
cd "$(dirname "$0")/.."
rm -f build/emu10.ram
./venv/bin/python emu/mon.py build/emu10.mon "pmemsave 0x80000000 0x10000000 build/emu10.ram" >/dev/null
./venv/bin/python - "$@" <<'P'
import re, sys
d = open("build/emu10.ram", "rb").read()
seen = set()
for m in re.finditer(rb"AppleSamsungSerial: Identified", d):
    a = m.start()
    b = d.find(b"\0", a)
    s = d[a:b].decode("latin1")
    if len(s) > 100 and s not in seen:
        seen.add(s)
        print("@%x" % (0x80000000 + a), s[:6000])
P
