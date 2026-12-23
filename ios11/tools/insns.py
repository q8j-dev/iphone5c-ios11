import collections
import json

import cache
import numpy as np

c = cache.Cache("../build/cache11")
S = json.load(open("../build/closure.json"))["/System/Library/CoreServices/SpringBoard.app/SpringBoard"]
C = [
    ("branch b", 0xFC000000, 0x14000000), ("branch bl", 0xFC000000, 0x94000000), ("b.cond", 0xFF000010, 0x54000000),
    ("cbz/cbnz", 0x7E000000, 0x34000000), ("tbz/tbnz", 0x7E000000, 0x36000000), ("br/blr/ret", 0xFE000000, 0xD6000000),
    ("adr", 0x9F000000, 0x10000000), ("adrp", 0x9F000000, 0x90000000),
    ("add/sub imm", 0x1F000000, 0x11000000), ("logic imm", 0x1F800000, 0x12000000), ("mov wide", 0x1F800000, 0x12800000),
    ("bitfield", 0x1F800000, 0x13000000), ("extr", 0x1F800000, 0x13800000),
    ("logic reg", 0x1F000000, 0x0A000000), ("add/sub reg", 0x1F000000, 0x0B000000), ("mul 3src", 0x1F000000, 0x1B000000),
    ("adc", 0x1FE00000, 0x1A000000), ("ccmp", 0x1FE00000, 0x1A400000), ("csel", 0x1FE00000, 0x1A800000), ("2src/1src", 0x1FE00000, 0x1AC00000),
    ("ldr literal", 0x3B000000, 0x18000000), ("ldp/stp int", 0x3E000000, 0x28000000), ("ldp/stp fp", 0x3E000000, 0x2C000000),
    ("exclusive/acqrel", 0x3F000000, 0x08000000), ("ldst int", 0x3E000000, 0x38000000), ("ldst fp", 0x3E000000, 0x3C000000),
    ("simd ldst multi", 0xBE000000, 0x0C000000), ("svc", 0xFFE0001F, 0xD4000001), ("brk", 0xFFE0001F, 0xD4200000), ("sys/msr/mrs/hint", 0xFF000000, 0xD5000000),
    ("aes", 0xFF3E0C00, 0x4E280800), ("sha", 0xFF208C00, 0x5E000000), ("sha2", 0xFF3E0C00, 0x5E280800),
    ("scalar fp", 0x5F000000, 0x1E000000), ("scalar fp 3src", 0x5F000000, 0x1F000000),
    ("simd", 0x9E000000, 0x0E000000), ("simd scalar", 0xDE000000, 0x5E000000),
]
tot = collections.Counter()
w64 = collections.Counter()
hi = []
fb = []
for p in S:
    m = c.bypath[p]
    for g, s, a, z, *_ in m.sects:
        if s != "__text" or not z:
            continue
        w = np.frombuffer(c.d, "<u4", z // 4, c.off(a))
        left = np.ones(len(w), bool)
        for n, k, v in C:
            h = ((w & k) == v) & left
            x = int(h.sum())
            tot[n] += x
            if n in ("add/sub imm", "logic imm", "mov wide", "bitfield", "extr", "logic reg", "add/sub reg", "mul 3src", "adc", "ccmp", "csel", "2src/1src", "cbz/cbnz"):
                w64[n] += int((h & (w >> 31 == 1)).sum())
            left &= ~h
        tot["other"] += int(left.sum())
        tot["all"] += len(w)
        h = np.nonzero((w & 0xFFFFFFE0) == 0xF2C00020)[0]
        for i in h:
            hi.append((p.split("/")[-1], a + 4 * int(i)))
        for n, k, v in (("fp64x2", 0xFFE0FC00, 0x4E60D400), ("frint/fcvt dbl", 0xFF3FFC00, 0x4E21B800)):
            tot["~" + n] += int(((w & k) == v).sum())
A = tot["all"]
print("instructions", A)
for n, v in tot.most_common():
    print("%-20s %10d %6.2f%%  64-bit %s" % (n, v, 100 * v / A, "%5.1f%%" % (100 * w64[n] / v) if n in w64 and v else ""))
print("movk x,#1,lsl32:", len(hi), collections.Counter(x[0] for x in hi).most_common(12))
