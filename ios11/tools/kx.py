import struct
import sys

import dk


def find(s):
    b = s.encode()
    i = -1
    while True:
        i = dk.d.find(b, i + 1)
        if i < 0:
            return
        for n, a, vs, fo, fs in dk.m.segs:
            if fo <= i < fo + fs:
                yield a + i - fo


def refs(lo, hi, targets):
    c = dk.Cs(dk.CS_ARCH_ARM, dk.CS_MODE_THUMB)
    c.skipdata = True
    o = dk.off(lo)
    regs = {}
    for a, sz, mn, op in c.disasm_lite(dk.d[o:o + hi - lo], lo):
        p = op.split(", ")
        if mn == "movw":
            regs[p[0]] = int(p[1][1:], 0)
        elif mn == "movt" and p[0] in regs:
            regs[p[0]] = regs[p[0]] & 0xFFFF | int(p[1][1:], 0) << 16
        elif mn in ("ldr", "ldr.w") and len(p) == 3 and p[1] == "[pc":
            try:
                regs[p[0]] = dk.word((a + 4 & ~3) + int(p[2].strip("#]"), 0)) or 0
            except ValueError:
                pass
        elif mn == "add" and p[-1] == "pc" and p[0] in regs:
            v = regs.pop(p[0]) + a + 4 & 0xFFFFFFFF
            if v in targets:
                yield a, v


if __name__ == "__main__":
    t = {}
    for s in sys.argv[2:]:
        for a in find(s):
            t[a] = s
            print("string %x %r" % (a, dk.text(a)))
    lo, hi = (int(x, 16) for x in sys.argv[1].split("-"))
    for a, v in refs(lo, hi, t):
        print("ref %x -> %x %s" % (a, v, t[v]))
